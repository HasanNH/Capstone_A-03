/* actuate.c
 * Node tidak memutuskan apa pun. Node menjalankan perintah dan melaporkan hasilnya dengan jujur:
 * IR terkirim tidak sama dengan AC menurut. Urutan cek: id, field tak dikenal (v1.0.5), format, duplikat,
 * waktu, too_soon, busy, kode IR ada, servo. IR dikirim berurutan (LED cuma satu), verifikasi per AC boleh
 * bersamaan. Antrean penuh dijawab queue_full dari task mqtt (v1.0.5).
 */
#include "actuate.h"
#include "contract.h"
#include "config.h"
#include "health.h"
#include "events.h"
#include "timekeep.h"
#include "mqtt_link.h"
#include "supervisor.h"
#include "sampler.h"
#include "irraw.h"
#include "servo.h"
#include "board_api.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

static const char *TAG = "act";

enum { ST_UNKNOWN = 0, ST_COMMANDED, ST_ON, ST_OFF };
static const char *s_st_name[] = {"unknown", "commanded", "on", "off"};
enum { EXP_NONE = 0, EXP_COOL, EXP_OFF };

typedef struct {
    char topic[96];
    char data[400];
} raw_cmd_t;

/* Antrean perintah dari task mqtt ke task actuate. v1.0.5: 8 (sebelumnya 4), 8 x 496 byte heap */
#define ACT_QUEUE_LEN 8

typedef struct {
    bool    active;
    int     expect;
    float   t0;
    float   best;
    int64_t start_ms;
    int64_t last_read_ms;
    char    id[33];
} verify_t;

typedef struct {
    char id[33];
    char last[20];
} dedup_t;

static QueueHandle_t s_q;
static volatile int s_state[MAX_AC];
static verify_t s_ver[MAX_AC];
static int64_t s_last_accept[MAX_AC];
static dedup_t s_dd[16];
static int s_dd_idx = 0;

const char *actuate_state_str(int i) { return (i >= 0 && i < MAX_AC) ? s_st_name[s_state[i]] : "unknown"; }

static void dd_set(const char *id, const char *state)
{
    for (int i = 0; i < 16; i++) if (!strcmp(s_dd[i].id, id)) { str_copy(s_dd[i].last, state, sizeof(s_dd[i].last)); return; }
    str_copy(s_dd[s_dd_idx].id, id, sizeof(s_dd[0].id));
    str_copy(s_dd[s_dd_idx].last, state, sizeof(s_dd[0].last));
    s_dd_idx = (s_dd_idx + 1) % 16;
}

static const char *dd_find(const char *id)
{
    for (int i = 0; i < 16; i++) if (s_dd[i].id[0] && !strcmp(s_dd[i].id, id)) return s_dd[i].last;
    return NULL;
}

#define ACK_JSON_MAX 420

/* Bentuk JSON ack (kontrak 4.5). Dipakai task actuate dan, untuk queue_full, task mqtt (v1.0.5):
 * hanya membaca g_cfg, jam, dan s_state, tidak menyentuh tabel dedup. */
static void build_ack(char *js, size_t sz, int ac, const char *id, const char *state, const char *reason, const char *extra)
{
    char ts[32] = "null";
    int64_t ep;
    if (timekeep_get(&ep, NULL)) { char iso[24]; iso8601_utc(ep, iso, sizeof(iso)); snprintf(ts, sizeof(ts), "\"%s\"", iso); }
    char idesc[70];
    json_escape(id ? id : "", idesc, sizeof(idesc));
    snprintf(js, sz, "{\"node\":\"%s\",\"ac\":\"%s\",\"id\":\"%s\",\"ts\":%s,\"state\":\"%s\"%s%s%s%s%s,\"ac_state\":\"%s\"}",
             g_cfg.node_id, (ac >= 0) ? g_cfg.ac[ac].id : "?", idesc, ts, state,
             reason ? ",\"reason\":\"" : "", reason ? reason : "", reason ? "\"" : "",
             extra ? "," : "", extra ? extra : "", (ac >= 0) ? s_st_name[s_state[ac]] : "unknown");
}

/* extra: potongan JSON tambahan (tanpa koma di depan), boleh NULL */
static void send_ack(int ac, const char *id, const char *state, const char *reason, const char *extra)
{
    char js[ACK_JSON_MAX];
    build_ack(js, sizeof(js), ac, id, state, reason, extra);
    if (id && id[0] && strcmp(state, "duplicate") != 0) dd_set(id, state);
    mqtt_link_publish(LEAF_ACK, js, QOS_ACK, false, 0);
    ESP_LOGI(TAG, "ack %s %s %s %s", (ac >= 0) ? g_cfg.ac[ac].id : "?", id ? id : "", state, reason ? reason : "");
    if (ac >= 0) supervisor_status_now();
}

static bool code_path(int ac, const char *state, char *path, size_t sz)
{
    snprintf(path, sz, SD_BASE "/IRCMD/%s/%s.TXT", g_cfg.ac[ac].lib, state);
    sd_lock();
    bool ok = file_exists(path);
    sd_unlock();
    return ok;
}

static bool read_grille(int ac, float *t)
{
    float rh;
    uint8_t q = board_read_grille(ac, t, &rh);
    return q == Q_OK || q == Q_RETRY;
}

static float room_median(void)
{
    sampler_latest_t L;
    sampler_get_latest(&L);
    if (L.valid && L.room_n > 0) return L.room_median;
    int n = 0;
    float m = sampler_read_room_median(&n);
    return n ? m : NAN;
}

/* Arahkan servo (kalau aktif), kirim kode IR, lepas servo */
static esp_err_t aim_and_send(int ac, const char *path)
{
    int32_t *dur = malloc(sizeof(int32_t) * IR_MAX_DUR);
    if (!dur) return ESP_ERR_NO_MEM;
    int n = 0;
    uint32_t carrier = IR_CARRIER_DEF;
    esp_err_t e = irraw_load(path, dur, IR_MAX_DUR, &n, &carrier);
    if (e != ESP_OK) { free(dur); return e; }
    bool moved = false;
    if (g_cfg.servo) {
        int us = config_ac_aim_us(ac);
        if (board_adapter_present() || servo_last_us() != us) {
            servo_aim(us);
            moved = true;
        }
    }
    e = irraw_send(dur, n, carrier);
    if (moved) servo_release();
    free(dur);
    return e;
}

esp_err_t actuate_send_state(int ac, const char *state)
{
    char path[80];
    if (ac < 0 || ac >= g_cfg.ac_count) return ESP_ERR_INVALID_ARG;
    if (!code_path(ac, state, path, sizeof(path))) {
        health_raise(H_IR_CODE_MISSING, "%s", path);
        return ESP_ERR_NOT_FOUND;
    }
    return aim_and_send(ac, path);
}

static int ac_from_topic(const char *topic)
{
    /* .../ac/{id}/cmd */
    const char *p = strstr(topic, "/ac/");
    if (!p) return -1;
    p += 4;
    const char *e = strchr(p, '/');
    if (!e) return -1;
    char id[8];
    size_t n = (size_t)(e - p);
    if (n >= sizeof(id)) return -1;
    memcpy(id, p, n);
    id[n] = 0;
    for (int i = 0; i < g_cfg.ac_count; i++) if (!strcmp(g_cfg.ac[i].id, id)) return i;
    return -1;
}

/* R0 (v1.0.5): hanya kunci ini yang dikenal kontrak v2. Kunci lain (misalnya "fan") ditolak, supaya BEMS
 * dan log tidak mencatat setelan yang tidak pernah dikirim ke AC. */
static const char *const s_cmd_keys[] = {"id", "ts", "power", "mode", "setpoint_c", "expect"};

static const cJSON *first_unknown_key(const cJSON *obj)
{
    if (!cJSON_IsObject(obj)) return NULL;
    for (const cJSON *it = obj->child; it; it = it->next) {
        bool known = false;
        for (size_t k = 0; k < sizeof(s_cmd_keys) / sizeof(s_cmd_keys[0]); k++)
            if (it->string && !strcmp(it->string, s_cmd_keys[k])) { known = true; break; }
        if (!known) return it;
    }
    return NULL;
}

/* Potongan "field":"<nama>" untuk ack. Nama dibatasi 24 karakter ASCII cetak (byte lain jadi '?'),
 * supaya potongan UTF-8 tidak membuat JSON ack tidak sah, lalu di-escape. */
static void field_extra(const char *name, char *out, size_t sz)
{
    char clean[25];
    size_t n = 0;
    for (const char *p = name ? name : ""; *p && n < 24; p++) {
        unsigned char c = (unsigned char)*p;
        clean[n++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    clean[n] = 0;
    char esc[64];
    json_escape(clean, esc, sizeof(esc));
    snprintf(out, sz, "\"field\":\"%s\"", esc);
}

static void handle(raw_cmd_t *rc)
{
    int ac = ac_from_topic(rc->topic);
    if (ac < 0) return;
    cJSON *j = cJSON_Parse(rc->data);
    if (!j) { send_ack(ac, "", "rejected", "bad_format", NULL); return; }
    const cJSON *jid = cJSON_GetObjectItemCaseSensitive(j, "id");
    const cJSON *jts = cJSON_GetObjectItemCaseSensitive(j, "ts");
    const cJSON *jpw = cJSON_GetObjectItemCaseSensitive(j, "power");
    const cJSON *jmd = cJSON_GetObjectItemCaseSensitive(j, "mode");
    const cJSON *jsp = cJSON_GetObjectItemCaseSensitive(j, "setpoint_c");
    const cJSON *jex = cJSON_GetObjectItemCaseSensitive(j, "expect");
    char id[33] = "";
    if (cJSON_IsString(jid) && jid->valuestring) str_copy(id, jid->valuestring, sizeof(id));
    if (!cJSON_IsString(jid) || !jid->valuestring) { send_ack(ac, "", "rejected", "bad_format", NULL); goto out; }
    if (!str_is_ident(jid->valuestring, 1, 32)) { send_ack(ac, id, "rejected", "bad_id", NULL); goto out; }
    const cJSON *unk = first_unknown_key(j);
    if (unk) {
        char extra[72];
        field_extra(unk->string, extra, sizeof(extra));
        send_ack(ac, id, "rejected", "unsupported_field", extra);
        goto out;
    }

    char state[20];
    int64_t ts = 0;
    bool fmt_ok = cJSON_IsString(jts) && iso8601_parse(jts->valuestring, &ts) && cJSON_IsString(jpw);
    bool on = fmt_ok && !strcmp(jpw->valuestring, "on");
    bool off = fmt_ok && !strcmp(jpw->valuestring, "off");
    if (!(on || off)) fmt_ok = false;
    if (on) {
        if (!cJSON_IsString(jmd) || strcmp(jmd->valuestring, "cool") != 0 || !cJSON_IsNumber(jsp) ||
            jsp->valuedouble != floor(jsp->valuedouble) || jsp->valuedouble < 10 || jsp->valuedouble > 35) fmt_ok = false;
        else snprintf(state, sizeof(state), "COOL_%d", (int)jsp->valuedouble);
    } else {
        str_copy(state, "OFF", sizeof(state));
    }
    int expect = EXP_NONE;
    if (jex) {
        if (!cJSON_IsString(jex)) fmt_ok = false;
        else if (!strcmp(jex->valuestring, "cool")) expect = EXP_COOL;
        else if (!strcmp(jex->valuestring, "off")) expect = EXP_OFF;
        else if (strcmp(jex->valuestring, "none") != 0) fmt_ok = false;
    }
    /* expect harus searah dengan power: on hanya boleh cool/none, off hanya boleh off/none */
    if ((on && expect == EXP_OFF) || (off && expect == EXP_COOL)) fmt_ok = false;
    if (!fmt_ok) { send_ack(ac, id, "rejected", "bad_format", NULL); goto out; }

    const char *prev = dd_find(id);
    if (prev) {
        char extra[48];
        snprintf(extra, sizeof(extra), "\"prev\":\"%s\"", prev);
        send_ack(ac, id, "duplicate", NULL, extra);
        goto out;
    }
    int64_t now_ep;
    if (!timekeep_get(&now_ep, NULL)) { send_ack(ac, id, "rejected", "time_invalid", NULL); goto out; }
    int64_t age = now_ep - ts;
    if (age > g_cfg.cmd_ttl_s || age < -g_cfg.cmd_ttl_s) { send_ack(ac, id, "rejected", "stale", NULL); goto out; }
    int64_t now = mono_ms();
    if (s_last_accept[ac] && now - s_last_accept[ac] < (int64_t)g_cfg.cmd_min_gap_s * 1000) {
        send_ack(ac, id, "rejected", "too_soon", NULL);
        goto out;
    }
    if (s_ver[ac].active) { send_ack(ac, id, "busy", NULL, NULL); goto out; }
    char path[80];
    if (!code_path(ac, state, path, sizeof(path))) {
        health_raise(H_IR_CODE_MISSING, "%s", path);
        send_ack(ac, id, "rejected", "unsupported_state", NULL);
        goto out;
    }
    if (g_cfg.ac_count > 1 && (!g_cfg.servo || !g_cfg.ac[ac].aim_set)) {
        send_ack(ac, id, "rejected", "aim_unset", NULL);
        goto out;
    }
    if (g_cfg.servo && !board_adapter_present() && servo_last_us() != config_ac_aim_us(ac)) {
        send_ack(ac, id, "rejected", "no_servo_power", NULL);
        goto out;
    }
    s_last_accept[ac] = now;

    /* Cek awal: apakah perubahan bisa dibuktikan lewat grille. Verifikasi memakai selisih grille
     * terhadap nilai awalnya sendiri. Median ruangan hanya dipakai untuk mendeteksi AC yang sudah
     * dalam kondisi diminta, jadi kalau median tidak ada, verifikasi tetap berjalan. */
    float g0 = NAN;
    bool have_g = g_cfg.ac[ac].grille >= 0 && read_grille(ac, &g0);
    float med = room_median();
    bool already = false;
    if (have_g && !isnan(med) && expect != EXP_NONE) {
        if (expect == EXP_COOL && (med - g0) >= g_cfg.verify_delta_c) already = true;
        if (expect == EXP_OFF && fabsf(med - g0) < g_cfg.verify_delta_c / 2.0f) already = true;
    }
    esp_err_t e = aim_and_send(ac, path);
    if (e != ESP_OK) {
        send_ack(ac, id, "failed", e == ESP_ERR_NOT_FOUND ? "code_load" : "ir_tx", NULL);
        goto out;
    }
    health_clear(H_IR_CODE_MISSING);
    char det[64];
    snprintf(det, sizeof(det), "%s %s %s", g_cfg.ac[ac].id, id, state);
    events_emit(LVL_INFO, "IR_SENT", NULL, det, NULL);
    s_state[ac] = ST_COMMANDED;
    if (expect == EXP_NONE) {
        send_ack(ac, id, "sent_unverified", "expect_none", NULL);
    } else if (!have_g) {
        send_ack(ac, id, "sent_unverified", "no_grille", NULL);
    } else if (already) {
        send_ack(ac, id, "sent_unverifiable", "already_in_state", NULL);
    } else {
        verify_t *v = &s_ver[ac];
        v->active = true;
        v->expect = expect;
        v->t0 = g0;
        v->best = 0;
        v->start_ms = mono_ms();
        v->last_read_ms = v->start_ms;
        str_copy(v->id, id, sizeof(v->id));
        send_ack(ac, id, "sent", NULL, NULL);
    }
out:
    cJSON_Delete(j);
}

static void verify_tick(void)
{
    int64_t now = mono_ms();
    for (int ac = 0; ac < g_cfg.ac_count; ac++) {
        verify_t *v = &s_ver[ac];
        if (!v->active || now - v->last_read_ms < 5000) continue;
        v->last_read_ms = now;
        float g;
        if (read_grille(ac, &g)) {
            float dT = (v->expect == EXP_COOL) ? (v->t0 - g) : (g - v->t0);
            if (dT > v->best) v->best = dT;
            if (dT >= g_cfg.verify_delta_c) {
                s_state[ac] = (v->expect == EXP_COOL) ? ST_ON : ST_OFF;
                v->active = false;
                char extra[64];
                snprintf(extra, sizeof(extra), "\"dT\":%.1f,\"t_ms\":%lld", dT, (long long)(now - v->start_ms));
                send_ack(ac, v->id, "confirmed", "grille_delta", extra);
                health_clear(H_ACT_NOT_CONFIRMED);
                continue;
            }
        }
        if (now - v->start_ms > (int64_t)g_cfg.verify_window_s * 1000) {
            s_state[ac] = ST_UNKNOWN;
            v->active = false;
            char extra[64];
            snprintf(extra, sizeof(extra), "\"dT\":%.1f,\"t_ms\":%lld", v->best, (long long)(now - v->start_ms));
            send_ack(ac, v->id, "not_confirmed", "no_change", extra);
            health_raise(H_ACT_NOT_CONFIRMED, "%s", g_cfg.ac[ac].id);
        }
    }
}

/* R1 (v1.0.5): antrean penuh tetap dijawab. Berjalan di task mqtt (callback esp-mqtt), jadi ack ditaruh di
 * outbox lewat mqtt_link_enqueue (tidak menunggu jaringan). Tidak dicatat di tabel dedup: perintah ini belum
 * diproses, dan tabel itu milik task actuate. */
static void ack_queue_full(const raw_cmd_t *rc)
{
    int ac = ac_from_topic(rc->topic);
    if (ac < 0) return;
    char id[33] = "";
    cJSON *j = cJSON_Parse(rc->data);
    if (j) {
        const cJSON *jid = cJSON_GetObjectItemCaseSensitive(j, "id");
        if (cJSON_IsString(jid) && jid->valuestring && str_is_ident(jid->valuestring, 1, 32))
            str_copy(id, jid->valuestring, sizeof(id));
        cJSON_Delete(j);
    }
    char js[ACK_JSON_MAX];
    build_ack(js, sizeof(js), ac, id, "rejected", "queue_full", NULL);
    int r = mqtt_link_enqueue(LEAF_ACK, js, QOS_ACK, false);
    ESP_LOGW(TAG, "antrean perintah penuh (%d): ack %s %s rejected queue_full%s", ACT_QUEUE_LEN, g_cfg.ac[ac].id, id,
             r < 0 ? " GAGAL masuk outbox" : "");
}

static void on_cmd(const char *topic, int tlen, const char *data, int dlen)
{
    raw_cmd_t rc;
    int tl = tlen < (int)sizeof(rc.topic) - 1 ? tlen : (int)sizeof(rc.topic) - 1;
    int dl = dlen < (int)sizeof(rc.data) - 1 ? dlen : (int)sizeof(rc.data) - 1;
    memcpy(rc.topic, topic, tl);
    rc.topic[tl] = 0;
    memcpy(rc.data, data, dl);
    rc.data[dl] = 0;
    if (dlen >= (int)sizeof(rc.data)) rc.data[0] = 0;     /* terlalu panjang: jadikan bad_format */
    if (xQueueSend(s_q, &rc, 0) != pdTRUE) ack_queue_full(&rc);
}

static void actuate_task(void *arg)
{
    sup_register(HB_ACTUATE, 120);
    raw_cmd_t *rc = malloc(sizeof(raw_cmd_t));
    for (;;) {
        if (rc && xQueueReceive(s_q, rc, pdMS_TO_TICKS(1000)) == pdTRUE) handle(rc);
        verify_tick();
        sup_beat(HB_ACTUATE);
        if (g_cfg.servo && !board_adapter_present()) {
            if (!health_active(H_ACT_SERVO_NOPWR)) health_raise(H_ACT_SERVO_NOPWR, "adaptor lepas");
        } else {
            health_clear(H_ACT_SERVO_NOPWR);
        }
    }
}

void actuate_start(void)
{
    if (g_cfg.ac_count > 1) {
        bool unset = !g_cfg.servo;
        for (int i = 0; i < g_cfg.ac_count; i++) if (!g_cfg.ac[i].aim_set) unset = true;
        if (unset) health_raise(H_ACT_AIM_UNSET, "servo=0 atau acN_aim_us belum diisi");
    }
    irraw_init();
    if (g_cfg.servo) servo_init();
    s_q = xQueueCreate(ACT_QUEUE_LEN, sizeof(raw_cmd_t));
    mqtt_link_set_cmd_cb(on_cmd);
    xTaskCreate(actuate_task, "actuate", 6144, NULL, 6, NULL);
}
