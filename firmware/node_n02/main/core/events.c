/* events.c - pencatatan kejadian: konsol, EVENTS.LOG di SD, antrean topik MQTT event.
 *
 * v1.0.4 (perbaikan A2, A3, A5):
 * - Event yang muncul sebelum nomor boot diketahui (config, SECRET.TXT) ditahan di RAM, lalu ditulis
 *   dengan nomor boot yang benar saat events_boot_ready() dipanggil. Sebelumnya tercatat boot = 0.
 * - EVENTS.LOG ditulis oleh satu task penulis (evlog), bukan langsung oleh task pemanggil. Task sampler
 *   dan task MQTT tidak lagi tertahan oleh fsync. Selama SD gagal atau dicabut, baris ditahan di RAM
 *   (maks EVSD_LEN) dan ditulis begitu kartu kembali. Baris yang terpaksa dibuang dihitung dan dicatat.
 * - Antrean MQTT aktif sejak boot. Event dibuang menurut tingkat kepentingan (prio_of): BOOT dan E-SYS-*
 *   paling akhir, lalu REC_LOST/E-SD-RAMQ-DROP/TIME_SYNC, event biasa paling dulu.
 */
#include "events.h"
#include "health.h"
#include "config.h"
#include "nodeinfo.h"
#include "timekeep.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "evt";

#define EVQ_LEN    32          /* antrean topik MQTT event */
#define EVQ_SZ     360
#define EVSD_LEN   48          /* baris EVENTS.LOG yang menunggu ditulis */
#define EVSD_SZ    300
#define EVPRE_LEN  24          /* event sebelum nomor boot diketahui */

typedef struct {
    lvl_t   lvl;
    int64_t up;
    char    code[32];
    char    state[10];
    bool    has_state;
    char    detail[128];
    char    extra[96];
    bool    has_extra;
} pre_t;

static SemaphoreHandle_t s_mx;
static TaskHandle_t s_writer;

static char s_q[EVQ_LEN][EVQ_SZ];
static uint8_t s_qprio[EVQ_LEN];     /* 0 biasa, 1 penting, 2 paling penting */
static int s_qn = 0;
static uint32_t s_q_dropped = 0;

static char s_sd[EVSD_LEN][EVSD_SZ];
static int s_sd_head = 0, s_sd_n = 0;
static uint32_t s_sd_dropped = 0;
static volatile bool s_sd_en = false;
static volatile bool s_writing = false;

static pre_t s_pre[EVPRE_LEN];
static int s_pre_n = 0;
static uint32_t s_pre_dropped = 0;
static volatile bool s_boot_ready = false;

/* ---------- penulis EVENTS.LOG ---------- */
static void writer_task(void *arg)
{
    static char line[EVSD_SZ];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        if (!s_sd_en || !s_boot_ready) continue;
        xSemaphoreTake(s_mx, portMAX_DELAY);
        bool any = s_sd_n > 0 || s_sd_dropped > 0;
        if (any) s_writing = true;
        xSemaphoreGive(s_mx);
        if (!any) continue;
        sd_lock();
        bool newfile = !file_exists(EVENTS_FILE);
        FILE *f = fopen(EVENTS_FILE, "a");
        if (f) {
            if (newfile) fputs("boot,up_ms,epoch,t_src,tingkat,kode,detail\n", f);
            for (;;) {
                xSemaphoreTake(s_mx, portMAX_DELAY);
                bool have = s_sd_n > 0;
                uint32_t dropped = s_sd_dropped;
                if (have) {
                    memcpy(line, s_sd[s_sd_head], EVSD_SZ);
                    s_sd_head = (s_sd_head + 1) % EVSD_LEN;
                    s_sd_n--;
                } else {
                    s_sd_dropped = 0;
                }
                xSemaphoreGive(s_mx);
                if (!have) {
                    if (dropped) fprintf(f, "%lu,%lld,,none,WARN,EVENTS_DROPPED,%lu baris event hilang karena antrean penuh\n",
                                         (unsigned long)nodeinfo_boot(), (long long)mono_ms(), (unsigned long)dropped);
                    break;
                }
                fputs(line, f);
            }
            fflush(f);
            fsync(fileno(f));
            fclose(f);
        }
        sd_unlock();
        s_writing = false;
    }
}

void events_init(void)
{
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
    if (!s_writer) xTaskCreate(writer_task, "evlog", 3584, NULL, 3, &s_writer);
}

void events_sd_enable(bool en)
{
    s_sd_en = en;
    if (en && s_writer) xTaskNotifyGive(s_writer);
}

void events_mqtt_enable(bool en) { (void)en; }   /* sejak v1.0.4 antrean MQTT selalu aktif */

bool events_flush(int timeout_ms)
{
    int64_t end = mono_ms() + timeout_ms;
    for (;;) {
        if (s_writer) xTaskNotifyGive(s_writer);
        if (!s_sd_en) return false;
        if (s_sd_n == 0 && !s_writing) return true;
        if (mono_ms() > end) return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/* Tingkat kepentingan event untuk antrean MQTT.
 * 2: BOOT, E-SYS-*, E-CFG-HW-MISMATCH (menentukan validitas boot dan kunci dedup, jarang terjadi).
 * 1: REC_LOST, E-SD-RAMQ-DROP, TIME_SYNC (bisa berulang tiap slot atau tiap jam saat gangguan lama).
 * 0: lainnya. Dua tingkat supaya REC_LOST yang berulang tidak menggusur BOOT. */
static uint8_t prio_of(const char *code)
{
    static const char *p2[] = {"BOOT", "E-SYS-", "E-CFG-HW-MISMATCH"};
    static const char *p1[] = {"REC_LOST", "E-SD-RAMQ-DROP", "TIME_SYNC"};
    for (size_t i = 0; i < sizeof(p2) / sizeof(p2[0]); i++) {
        size_t n = strlen(p2[i]);
        if (p2[i][n - 1] == '-' ? !strncmp(code, p2[i], n) : !strcmp(code, p2[i])) return 2;
    }
    for (size_t i = 0; i < sizeof(p1) / sizeof(p1[0]); i++) if (!strcmp(code, p1[i])) return 1;
    return 0;
}

/* Masukkan JSON ke antrean MQTT. Penuh: buang event tertua dari tingkat terendah yang ada, asalkan
 * tingkat itu tidak lebih tinggi dari event baru. Kalau semua yang di antrean lebih penting, event baru
 * yang dibuang. */
static void mq_push(const char *json, size_t n, uint8_t prio)
{
    if (s_qn == EVQ_LEN) {
        uint8_t lo = 255;
        for (int i = 0; i < s_qn; i++) if (s_qprio[i] < lo) lo = s_qprio[i];
        if (lo > prio) { s_q_dropped++; return; }
        int victim = 0;
        while (s_qprio[victim] != lo) victim++;
        memmove(s_q[victim], s_q[victim + 1], (size_t)(s_qn - victim - 1) * EVQ_SZ);
        memmove(&s_qprio[victim], &s_qprio[victim + 1], (size_t)(s_qn - victim - 1) * sizeof(s_qprio[0]));
        s_qn--;
        s_q_dropped++;
    }
    memcpy(s_q[s_qn], json, n + 1);
    s_qprio[s_qn] = prio;
    s_qn++;
}

static void sd_push(const char *line)
{
    if (s_sd_n == EVSD_LEN) {
        s_sd_head = (s_sd_head + 1) % EVSD_LEN;
        s_sd_n--;
        s_sd_dropped++;
    }
    int idx = (s_sd_head + s_sd_n) % EVSD_LEN;
    str_copy(s_sd[idx], line, EVSD_SZ);
    s_sd_n++;
}

static void log_console(lvl_t lvl, const char *code, const char *state, const char *detail)
{
    if (lvl == LVL_FAIL) ESP_LOGE(TAG, "%s %s %s", code, state ? state : "", detail ? detail : "");
    else if (lvl == LVL_WARN) ESP_LOGW(TAG, "%s %s %s", code, state ? state : "", detail ? detail : "");
    else ESP_LOGI(TAG, "%s %s %s", code, state ? state : "", detail ? detail : "");
}

/* Bentuk baris EVENTS.LOG dan JSON untuk event yang terjadi pada uptime 'up' */
static void emit_at(lvl_t lvl, const char *code, const char *state, const char *detail, const char *extra_json, int64_t up)
{
    int64_t ep_ms = 0;
    uint8_t ts = TSRC_NONE;
    bool valid = timekeep_get_ms(&ep_ms, &ts);
    int64_t epoch = valid ? (ep_ms - (mono_ms() - up)) / 1000 : 0;   /* waktu kejadian, bukan waktu tulis */
    uint32_t boot = nodeinfo_boot();

    /* Detail untuk berkas: koma diganti titik koma supaya kolom CSV tidak bergeser */
    char det[200];
    snprintf(det, sizeof(det), "%s%s%s", state ? state : "", (state && detail && detail[0]) ? " " : "", detail ? detail : "");
    for (char *p = det; *p; p++) if (*p == ',' || *p == '\n' || *p == '\r') *p = ';';
    char line[EVSD_SZ];
    if (valid) snprintf(line, sizeof(line), "%lu,%lld,%lld,%s,%s,%s,%s\n", (unsigned long)boot, (long long)up, (long long)epoch,
                        tsrc_name(ts), lvl_str(lvl), code, det);
    else snprintf(line, sizeof(line), "%lu,%lld,,%s,%s,%s,%s\n", (unsigned long)boot, (long long)up, tsrc_name(ts), lvl_str(lvl), code, det);

    char tsbuf[32] = "null";
    if (valid) {
        char iso[24];
        iso8601_utc(epoch, iso, sizeof(iso));
        snprintf(tsbuf, sizeof(tsbuf), "\"%s\"", iso);
    }
    char det_esc[220];
    json_escape(detail ? detail : "", det_esc, sizeof(det_esc));
    char json[EVQ_SZ];
    int n = snprintf(json, sizeof(json),
                     "{\"node\":\"%s\",\"boot\":%lu,\"up_ms\":%lld,\"ts\":%s,\"t_src\":\"%s\","
                     "\"lvl\":\"%s\",\"code\":\"%s\",\"state\":%s%s%s,\"detail\":\"%s\"%s%s}",
                     g_cfg.node_id, (unsigned long)boot, (long long)up, tsbuf, tsrc_name(ts),
                     lvl_str(lvl), code, state ? "\"" : "", state ? state : "null", state ? "\"" : "",
                     det_esc, extra_json ? "," : "", extra_json ? extra_json : "");

    xSemaphoreTake(s_mx, portMAX_DELAY);
    sd_push(line);
    if (n > 0 && n < (int)sizeof(json)) mq_push(json, (size_t)n, prio_of(code));
    xSemaphoreGive(s_mx);
    if (s_writer && s_sd_en) xTaskNotifyGive(s_writer);
}

void events_emit(lvl_t lvl, const char *code, const char *state, const char *detail, const char *extra_json)
{
    if (!s_mx) events_init();
    int64_t up = mono_ms();
    log_console(lvl, code, state, detail);
    if (!s_boot_ready) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        if (s_pre_n < EVPRE_LEN) {
            pre_t *p = &s_pre[s_pre_n++];
            p->lvl = lvl;
            p->up = up;
            str_copy(p->code, code, sizeof(p->code));
            p->has_state = state != NULL;
            str_copy(p->state, state ? state : "", sizeof(p->state));
            str_copy(p->detail, detail ? detail : "", sizeof(p->detail));
            p->has_extra = extra_json != NULL;
            str_copy(p->extra, extra_json ? extra_json : "", sizeof(p->extra));
        } else {
            s_pre_dropped++;
        }
        xSemaphoreGive(s_mx);
        return;
    }
    emit_at(lvl, code, state, detail, extra_json, up);
}

void events_boot_ready(void)
{
    if (!s_mx) events_init();
    if (s_boot_ready) return;
    s_boot_ready = true;
    for (int i = 0; i < s_pre_n; i++) {
        pre_t *p = &s_pre[i];
        emit_at(p->lvl, p->code, p->has_state ? p->state : NULL, p->detail, p->has_extra ? p->extra : NULL, p->up);
    }
    if (s_pre_dropped) {
        char d[48];
        snprintf(d, sizeof(d), "%lu event awal boot hilang", (unsigned long)s_pre_dropped);
        emit_at(LVL_WARN, "EVENTS_DROPPED", NULL, d, NULL, mono_ms());
    }
    s_pre_n = 0;
}

bool events_pop(char *out, size_t sz)
{
    if (!s_mx) return false;
    bool ok = false;
    uint32_t dropped = 0;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (s_qn > 0) {
        str_copy(out, s_q[0], sz);
        memmove(s_q[0], s_q[1], (size_t)(s_qn - 1) * EVQ_SZ);
        memmove(&s_qprio[0], &s_qprio[1], (size_t)(s_qn - 1) * sizeof(s_qprio[0]));
        s_qn--;
        ok = true;
    } else if (s_q_dropped) {
        dropped = s_q_dropped;
        s_q_dropped = 0;
    }
    xSemaphoreGive(s_mx);
    if (!ok && dropped) {
        /* Antrean sudah kosong: laporkan jumlah event yang terbuang selama putus */
        snprintf(out, sz, "{\"node\":\"%s\",\"boot\":%lu,\"up_ms\":%lld,\"ts\":null,\"t_src\":\"%s\",\"lvl\":\"WARN\","
                 "\"code\":\"EVENTS_DROPPED\",\"state\":null,\"detail\":\"%lu event MQTT terbuang karena antrean penuh\"}",
                 g_cfg.node_id, (unsigned long)nodeinfo_boot(), (long long)mono_ms(), tsrc_name(timekeep_src()), (unsigned long)dropped);
        ok = true;
    }
    return ok;
}

int events_pending(void) { return s_qn; }
