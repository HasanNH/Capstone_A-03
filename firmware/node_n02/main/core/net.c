/* net.c - satu jalur berurutan. Duplikat bisa terjadi, data tidak hilang (backend dedup (node, boot, seq)). */
#include "net.h"
#include "contract.h"
#include "mqtt_link.h"
#include "datalog.h"
#include "record.h"
#include "events.h"
#include "health.h"
#include "config.h"
#include "nodeinfo.h"
#include "timekeep.h"
#include "supervisor.h"
#include "board_api.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <ctype.h>
#include <strings.h>

static const char *TAG = "net";

static TaskHandle_t s_task;
static volatile int32_t s_backlog = -1;      /* 32 bit: dibaca supervisor dari core lain */
static volatile uint32_t s_seq_sent = 0;
static bool s_full = false;
static uint32_t s_last_conn_seen = 0;

int64_t net_backlog_s(void) { return s_backlog; }
uint32_t net_seq_sent(void) { return s_seq_sent; }

int ircmd_list_states(const char *lib, char *out, size_t sz)
{
    int o = 0, n = 0;
    o += snprintf(out + o, sz - o, "[");
    char path[64];
    snprintf(path, sizeof(path), SD_BASE "/IRCMD/%s", lib);
    sd_lock();
    DIR *d = opendir(path);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL && o < (int)sz - 24) {
            const char *dot = strrchr(e->d_name, '.');
            if (!dot || strcasecmp(dot, ".TXT") != 0) continue;
            if (!strncasecmp(e->d_name, "README", 6)) continue;
            char st[24];
            size_t len = (size_t)(dot - e->d_name);
            if (len == 0 || len >= sizeof(st)) continue;
            for (size_t i = 0; i < len; i++) st[i] = (char)toupper((unsigned char)e->d_name[i]);
            st[len] = 0;
            o += snprintf(out + o, sz - o, "%s\"%s\"", n ? "," : "", st);
            n++;
        }
        closedir(d);
    }
    sd_unlock();
    snprintf(out + o, sz - o, "]");
    return n;
}

#define META_JSON_MAX 3072

size_t net_meta_json(char *buf, size_t sz)
{
    const cfg_t *c = &g_cfg;
    int o = 0;
    char esc[96], desc[64];
#define A(...) do { if (o < (int)sz) o += snprintf(buf + o, sz - o, __VA_ARGS__); } while (0)
    A("{\"node\":\"%s\",\"room\":\"%s\",\"hw\":\"%c\",\"fw\":\"%s\",\"cfg\":\"%08lx\",\"run\":\"%s\",\"interval_s\":%d,\"boot\":%lu,\"th\":[",
      c->node_id, c->room_id, board_hw_id(), A03_FW_VERSION, (unsigned long)c->hash, run_name(c->run), c->interval_s,
      (unsigned long)nodeinfo_boot());
    bool first = true;
    for (int i = 0; i < board_th_count(); i++) {
        if (!board_th_configured(i)) continue;
        json_escape(c->loc_t[i], esc, sizeof(esc));
        board_th_desc(i, desc, sizeof(desc));
        A("%s{\"i\":%d,\"loc\":\"%s\",%s}", first ? "" : ",", i, esc, desc);
        first = false;
    }
    A("],\"ac\":[");
    for (int i = 0; i < c->ac_count; i++) {
        json_escape(c->ac[i].loc, esc, sizeof(esc));
        A("%s{\"id\":\"%s\",\"loc\":\"%s\",\"lib\":\"%s\",\"aim_us\":", i ? "," : "", c->ac[i].id, esc, c->ac[i].lib);
        if (c->ac[i].aim_set) A("%d", c->ac[i].aim_us);
        else A("null");                                  /* belum ditetapkan di P4 */
        A(",\"grille\":");
        if (c->ac[i].grille >= 0) { board_grille_desc(c->ac[i].grille, desc, sizeof(desc)); A("{%s}", desc); }
        else A("null");
        char states[400];
        ircmd_list_states(c->ac[i].lib, states, sizeof(states));
        A(",\"states\":%s}", states);
    }
    A("]");
    if (BOARD_HAS_GRILLE_X && c->gx_ch >= 0) {
        board_grille_desc(c->gx_ch, desc, sizeof(desc));
        A(",\"gx\":{\"ac\":\"%s\",%s}", c->gx_ac, desc);
    }
    A(",\"mq\":[");
    for (int i = 0; i < MAX_MQ; i++) {
        json_escape(c->loc_mq[i], esc, sizeof(esc));
        A("%s{\"i\":%d,\"loc\":\"%s\",\"src\":\"%s\",\"div\":%.3f}", i ? "," : "", i, esc, board_mq_src(), board_mq_div());
    }
    A("],\"vmon\":{\"enabled\":%s,\"div\":%.3f}}", board_vmon_enabled() ? "true" : "false", board_mq_div());
#undef A
    return (o < (int)sz) ? (size_t)o : 0;
}

static int64_t calc_delay(const record_t *r)
{
    int64_t now_ep;
    uint8_t src;
    bool valid = timekeep_get(&now_ep, &src);
    if (r->t_src != TSRC_NONE && valid) return now_ep - r->epoch;
    if (r->boot == nodeinfo_boot()) return (mono_ms() - r->up_ms) / 1000;
    return DELAY_NULL;
}

static bool is_live(int64_t d) { return d != DELAY_NULL && d <= 2LL * g_cfg.interval_s; }

/* Kirim satu record, kembalikan 0 kalau PUBACK diterima. stats=false untuk jalur live:
 * jalur live tidak boleh mengubah backlog_s dan seq_s yang menggambarkan posisi kirim ulang. */
static int send_record(const record_t *r, const csv_meta_t *m, bool *was_live, bool stats)
{
    static char json[JSON_DATA_MAX];
    int64_t d = calc_delay(r);
    bool live = is_live(d);
    if (was_live) *was_live = live;
    if (record_to_json(r, m, d, live, json, sizeof(json)) <= 0) {
        ESP_LOGE(TAG, "JSON record seq %lu melebihi %d byte, dilewati", (unsigned long)r->seq, JSON_DATA_MAX);
        return 0;
    }
    int rc = mqtt_link_publish(LEAF_DATA, json, QOS_DATA, false, PUBACK_TIMEOUT_MS);
    if (rc == -2) {
        if (!health_active(H_MQTT_PUBACK)) health_raise(H_MQTT_PUBACK, "seq %lu", (unsigned long)r->seq);
    }
    if (rc == 0 && stats) {
        s_seq_sent = r->seq;
        if (!live && r->t_src != TSRC_NONE && timekeep_valid()) {
            int64_t now_ep;
            timekeep_get(&now_ep, NULL);
            s_backlog = (int32_t)(now_ep - r->epoch);
        } else if (live) {
            s_backlog = 0;
        }
    }
    return rc;
}

/* ---------- jalur live ----------
 * Saat net masih menyusul tunggakan dari SD, record terbaru dikirim langsung sebagai live supaya BEMS
 * tetap punya data terkini. Record yang sudah terkirim lewat jalur ini dilewati saat kirim ulang mencapainya. */
#define LIVE_RING 256
_Static_assert(LIVE_RING > RAMQ_LEN, "ring live harus muat seluruh antrean RAM");
static uint32_t s_live_seq1[LIVE_RING];       /* seq + 1, 0 = kosong */
static int s_live_idx = 0;
static uint32_t s_live_boot = 0;
static uint32_t s_latest_seen = 0;
static bool s_caught_up = false;               /* kirim ulang terakhir kali sampai di ujung data SD */

static bool live_sent(const record_t *r)
{
    if (r->boot != s_live_boot) return false;
    for (int i = 0; i < LIVE_RING; i++) if (s_live_seq1[i] == r->seq + 1) return true;
    return false;
}

/* Catat record yang sudah di-PUBACK di luar jalur kirim ulang (jalur live dan antrean RAM), supaya
 * kirim ulang dari SD melewatinya. v1.0.4: record antrean RAM ikut dicatat, karena sejak perbaikan A1
 * record itu tetap ditulis ke SD setelah terkirim (LIVE_RING 256 > RAMQ_LEN 64). */
static void live_mark(const record_t *r)
{
    if (r->boot != s_live_boot) { memset(s_live_seq1, 0, sizeof(s_live_seq1)); s_live_boot = r->boot; s_live_idx = 0; }
    s_live_seq1[s_live_idx] = r->seq + 1;
    s_live_idx = (s_live_idx + 1) % LIVE_RING;
}

static void live_lane(void)
{
    record_t r;
    uint32_t gen;
    if (s_caught_up || !datalog_latest(&r, &gen) || gen == s_latest_seen) return;
    s_latest_seen = gen;                           /* satu percobaan per record baru */
    if (live_sent(&r)) return;                     /* sudah terkirim dari antrean RAM */
    if (!is_live(calc_delay(&r))) return;          /* sudah basi: biar kirim ulang yang mengurus */
    if (send_record(&r, NULL, NULL, false) != 0) return;
    live_mark(&r);
}

static void publish_meta(void)
{
    char *m = malloc(META_JSON_MAX);
    if (!m) return;
    size_t n = net_meta_json(m, META_JSON_MAX);
    if (n) mqtt_link_publish(LEAF_META, m, QOS_META, RETAIN_META, 0);
    else ESP_LOGE(TAG, "meta lebih dari %d byte, tidak dikirim", META_JSON_MAX);
    free(m);
}

static void net_task(void *arg)
{
    sup_register(HB_NET, 90);
    dl_ptr_t ptr = {0};
    uint32_t ptr_mount = 0;    /* datalog_mount_gen() saat pointer dimuat, 0 = belum dimuat */
    int ok_run = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));
        sup_beat(HB_NET);
        if (!mqtt_link_connected()) continue;
        if (mqtt_link_conn_count() != s_last_conn_seen) {
            s_last_conn_seen = mqtt_link_conn_count();
            s_caught_up = false;                   /* posisi kirim ulang belum diketahui tersusul */
            publish_meta();
        }
        /* 1. Antrean RAM (record yang belum bisa ditulis ke SD) */
        record_t r;
        uint32_t rid;
        while (mqtt_link_connected() && datalog_ramq_next_unsent(&r, &rid)) {
            if (!live_sent(&r)) {
                if (send_record(&r, NULL, NULL, true) != 0) break;
                live_mark(&r);                     /* kirim ulang dari SD nanti melewatinya */
            }
            datalog_ramq_mark_sent(rid);           /* dihapus storage setelah tertulis ke SD (A1) */
            sup_beat(HB_NET);
        }
        live_lane();
        /* 2. Dari SD, berurutan lewat pointer. Pointer dimuat ulang setelah setiap mount, karena kartu
         *    bisa saja diganti selama dicabut. Saat SD tidak ada, bagian ini dilewati. */
        int sent_since_save = 0;
        bool dirty = false, more = false;
        int guard = 0;
        if (datalog_sd_ok() && datalog_mount_gen() != ptr_mount) {
            ptr_mount = datalog_mount_gen();
            datalog_ptr_load(&ptr);
            s_caught_up = false;
        }
        for (guard = 0; guard < 200 && mqtt_link_connected() && datalog_sd_ok(); guard++) {
            csv_meta_t m;
            long next = 0;
            live_lane();
            int rc = datalog_read(&ptr, &r, &m, &next);
            if (rc == 0) {
                if (dirty) datalog_ptr_save(&ptr);
                dirty = false;
                if (datalog_ramq_unsent() == 0) s_backlog = 0;
                s_caught_up = true;
                break;
            }
            if (rc == 2) { datalog_ptr_save(&ptr); dirty = false; continue; }
            if (rc == 3) { ptr.offset = next; dirty = true; continue; }
            if (rc == -1) {
                ptr.offset = next;
                dirty = true;
                health_note(H_SD_BADLINE, "entri %d offset %ld", ptr.entry, next);
                continue;
            }
            if (live_sent(&r)) { ptr.offset = next; dirty = true; continue; }   /* sudah terkirim lewat jalur live */
            bool live = false;
            int s = send_record(&r, &m, &live, true);
            if (s != 0) { s_caught_up = false; if (dirty) datalog_ptr_save(&ptr); dirty = false; break; }
            ptr.offset = next;
            dirty = true;
            if (++ok_run >= 10) health_clear(H_MQTT_PUBACK);
            if (++sent_since_save >= 10) { datalog_ptr_save(&ptr); dirty = false; sent_since_save = 0; }
            if (!live) vTaskDelay(pdMS_TO_TICKS(1000 / g_cfg.replay_rate));
            sup_beat(HB_NET);
        }
        if (guard >= 200) more = true;
        if (dirty) datalog_ptr_save(&ptr);
        /* 3. Event */
        char ev[400];
        int k = 0;
        while (k++ < 32 && mqtt_link_connected() && events_pop(ev, sizeof(ev)))
            mqtt_link_publish(LEAF_EVENT, ev, QOS_EVENT, false, 0);
        if (more || events_pending() > 0) xTaskNotifyGive(s_task);   /* masih ada yang perlu dikirim */
    }
}

void net_start(bool full_mode)
{
    s_full = full_mode;
    events_mqtt_enable(true);
    xTaskCreate(net_task, "net", 8192, NULL, 5, &s_task);
    datalog_set_notify(s_task);
    if (mqtt_link_start(full_mode, s_task) != ESP_OK) ESP_LOGE(TAG, "klien MQTT gagal dimulai (mqtt_uri kosong?)");
}
