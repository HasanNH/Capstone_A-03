/* sampler.c
 * Bangun tepat di kelipatan interval jam dinding saat jam valid (semua node mencatat di detik yang sama).
 * Jadwal memakai jam monotonic; jam dinding hanya untuk label dan penyelarasan. Nomor slot tidak boleh mundur.
 */
#include "sampler.h"
#include "board_api.h"
#include "config.h"
#include "health.h"
#include "events.h"
#include "nodeinfo.h"
#include "timekeep.h"
#include "datalog.h"
#include "supervisor.h"
#include "sht31.h"
#include "driver/gpio.h"
#include <string.h>
#include <math.h>

static const char *TAG = "sampler";

static sampler_latest_t s_latest;
static SemaphoreHandle_t s_mx;
static const char *s_obs[MAX_AC] = {"unknown", "unknown", "unknown"};
static volatile bool s_heater = false;
static volatile int64_t s_heater_on_ms = 0;   /* dibaca task lain lewat mq_heater_on_ms(): rd64/wr64 */
static uint32_t s_heat_s = 0;
static int64_t s_heat_rem_ms = 0;     /* sisa milidetik supaya heat_s tidak terpotong tiap siklus */
static bool s_mq_lost = false;
static int64_t s_last_cycle_ms = 0;
static int64_t s_condense_since[MAX_GRILLE];

void mq_heater_set(bool on)
{
    gpio_set_level(PIN_MQ_EN, on ? 1 : 0);
    if (on && !s_heater) wr64(&s_heater_on_ms, mono_ms());
    s_heater = on;
}

bool mq_heater_on(void) { return s_heater; }
int64_t mq_heater_on_ms(void) { return s_heater ? mono_ms() - rd64(&s_heater_on_ms) : 0; }

void sampler_get_latest(sampler_latest_t *out)
{
    if (!s_mx) { memset(out, 0, sizeof(*out)); return; }
    xSemaphoreTake(s_mx, portMAX_DELAY);
    *out = s_latest;
    xSemaphoreGive(s_mx);
}

const char *sampler_ac_obs(int i) { return (i >= 0 && i < MAX_AC) ? s_obs[i] : "unknown"; }

float sampler_read_room_median(int *n_valid)
{
    float v[MAX_TH];
    int n = 0;
    for (int i = 0; i < board_th_count(); i++) {
        if (!board_th_configured(i)) continue;
        float t, rh;
        uint8_t q = board_read_th(i, &t, &rh);
        if (q == Q_OK || q == Q_RETRY) v[n++] = t;
    }
    if (n_valid) *n_valid = n;
    return n ? median_f(v, n) : NAN;
}

/* Aturan heater MQ (flowchart rev1 perbaikan no. 1 dan 2) */
static void mq_rules(record_t *r)
{
    int64_t now = mono_ms();
    int64_t dt = s_last_cycle_ms ? now - s_last_cycle_ms : 0;
    s_last_cycle_ms = now;
    if (!s_heater) {
        s_heat_s = 0;
        for (int i = 0; i < MAX_MQ; i++) r->mq[i].q = Q_HEATER_OFF;
        r->heat_s = 0;
        return;
    }
    bool all_low = true;
    int low_n = 0;
    for (int i = 0; i < MAX_MQ; i++) {
        bool low = (r->mq[i].q == Q_OK || r->mq[i].q == Q_RETRY || r->mq[i].q == Q_RANGE) && r->mq[i].mv < g_cfg.mq_off_mv;
        if (!low) all_low = false; else low_n++;
    }
    bool past60 = mq_heater_on_ms() > 60000;
    if (past60 && all_low) {
        if (!s_mq_lost) {
            s_mq_lost = true;
            health_raise(H_MQ_NOPWR, "semua kanal < %d mV setelah heater 60 s: modul tanpa tegangan atau kanal kosong, heat_s diulang dari 0",
                         g_cfg.mq_off_mv);
        }
        s_heat_s = 0;
        for (int i = 0; i < MAX_MQ; i++) r->mq[i].q = Q_MQ_NOPWR;
        r->rf |= RF_MQ_NOPWR;
    } else {
        if (s_mq_lost) {
            s_mq_lost = false;
            s_heat_s = 0;
            health_clear(H_MQ_NOPWR);
        } else {
            s_heat_rem_ms += dt;                     /* selisih uptime, bukan durasi nominal siklus */
            s_heat_s += (uint32_t)(s_heat_rem_ms / 1000);
            s_heat_rem_ms %= 1000;
        }
        if (past60 && low_n == 1) { if (!health_active(H_MQ_CH_DEAD)) health_raise(H_MQ_CH_DEAD, "satu kanal ~0 V"); }
        else health_clear(H_MQ_CH_DEAD);
    }
    board_note_mq_nopwr(s_mq_lost);              /* v1.0.5: tidak lagi dipakai menebak adaptor (F7) */
    r->heat_s = s_heat_s;
    if (s_heat_s < (uint32_t)g_cfg.mq_warmup_s) { if (!health_active(H_MQ_WARMUP)) health_raise(H_MQ_WARMUP, "heat_s=%lu", (unsigned long)s_heat_s); }
    else health_clear(H_MQ_WARMUP);

    bool sat = false, noisy = false;
    for (int i = 0; i < MAX_MQ; i++) {
        if (r->mq[i].q == Q_RANGE) sat = true;
        if ((r->mq[i].q == Q_OK || r->mq[i].q == Q_RETRY) && r->mq[i].sd > 20.0f) noisy = true;   /* ASUMSI ambang 20 mV */
    }
    if (sat) { if (!health_active(H_MQ_SATURATED)) health_raise(H_MQ_SATURATED, "tegangan pin > 95%% rentang"); }
    else health_clear(H_MQ_SATURATED);
    if (noisy) { if (!health_active(H_MQ_NOISY)) health_raise(H_MQ_NOISY, "sd > 20 mV"); }
    else health_clear(H_MQ_NOISY);
    nodeinfo_heat_set(s_heat_s, s_mq_lost);
}

static void power_rules(record_t *r)
{
    int32_t v5d = -1, v5a = -1;
    if (board_read_vmon(&v5d, &v5a)) {        /* A: pembagi yang tidak terpasang dideteksi di board_io.c */
        r->v5d_mv = v5d;
        r->v5a_mv = v5a;
        if (s_heater && mq_heater_on_ms() > 60000 && v5a >= 4000) {
            if (v5d < 4900) { r->rf |= RF_VH_OUT; if (!health_active(H_PWR_VH_LOW)) health_raise(H_PWR_VH_LOW, "+5VD %ld mV", (long)v5d); }
            else health_clear(H_PWR_VH_LOW);
            if (v5d > 5100) { r->rf |= RF_VH_OUT; if (!health_active(H_PWR_VH_HIGH)) health_raise(H_PWR_VH_HIGH, "+5VD %ld mV", (long)v5d); }
            else health_clear(H_PWR_VH_HIGH);
        }
    } else {
        r->v5d_mv = -1;
        r->v5a_mv = -1;
    }
    if (!board_adapter_present()) {
        r->rf |= RF_ADAPTER_LOST;
        /* Sejak v1.0.5 (F7) hanya bisa terjadi di A dengan vmon aktif; tidak lagi ditebak dari MQ (F9: teks sesuai sumber) */
        if (!health_active(H_PWR_ADAPTER_LOST)) health_raise(H_PWR_ADAPTER_LOST, "+5VA < 4000 mV dari vmon (siklus ini %ld mV)", (long)r->v5a_mv);
    } else {
        health_clear(H_PWR_ADAPTER_LOST);
    }
}

static const char *obs_of(const th_val_t *g, float med, bool med_ok)
{
    if (!med_ok || !(g->q == Q_OK || g->q == Q_RETRY)) return "unknown";
    float d = med - g->t;
    if (d >= g_cfg.verify_delta_c) return "cold_air";
    if (fabsf(d) < g_cfg.verify_delta_c / 2.0f) return "no_cold_air";
    return "unclear";
}

static void read_sensors(record_t *r)
{
    float temps[MAX_TH];
    int nt = 0;
    for (int i = 0; i < MAX_TH; i++) {
        r->th[i].q = Q_NOCFG;
        if (i < board_th_count() && board_th_configured(i)) {
            r->th[i].q = board_read_th(i, &r->th[i].t, &r->th[i].rh);
            if (r->th[i].q == Q_OK || r->th[i].q == Q_RETRY) temps[nt++] = r->th[i].t;
        }
    }
    for (int n = 0; n < MAX_GRILLE; n++) {
        r->g[n].q = Q_NOCFG;
        if (board_grille_configured(n)) r->g[n].q = board_read_grille(n, &r->g[n].t, &r->g[n].rh);
    }
    for (int i = 0; i < MAX_MQ; i++) {
        if (s_heater) r->mq[i].q = board_read_mq(i, &r->mq[i].mv, &r->mq[i].sd);
        else { r->mq[i].q = Q_HEATER_OFF; r->mq[i].mv = 0; r->mq[i].sd = 0; }
    }
    float med = nt ? median_f(temps, nt) : NAN;

    /* obs pasif per AC, kondensasi grille, grille hilang */
    char absent[24] = "";
    for (int i = 0; i < MAX_AC; i++) {
        if (i < g_cfg.ac_count) {
            s_obs[i] = obs_of(&r->g[i], med, nt > 0);
            /* Hanya grille yang dikonfigurasi tapi tidak terbaca. AC yang sengaja tanpa grille (none)
             * dicatat sekali saat mulai, tidak membuat node WARN terus. */
            bool bad = (g_cfg.ac[i].grille >= 0) && !(r->g[i].q == Q_OK || r->g[i].q == Q_RETRY);
            if (bad) { if (absent[0]) strcat(absent, " "); strcat(absent, g_cfg.ac[i].id); }
        } else {
            s_obs[i] = "unknown";
        }
    }
    if (absent[0]) { if (!health_active(H_GRILLE_ABSENT)) health_raise(H_GRILLE_ABSENT, "%s", absent); }
    else health_clear(H_GRILLE_ABSENT);
    bool condense = false;
    for (int n = 0; n < MAX_GRILLE; n++) {
        if ((r->g[n].q == Q_OK || r->g[n].q == Q_RETRY) && r->g[n].rh >= 98.0f) {
            if (!s_condense_since[n]) s_condense_since[n] = mono_ms();
            if (mono_ms() - s_condense_since[n] > 600000) condense = true;
        } else {
            s_condense_since[n] = 0;
        }
    }
    if (condense) { if (!health_active(H_GRILLE_CONDENSE)) health_raise(H_GRILLE_CONDENSE, "RH grille >= 98%% > 10 menit"); }
    else health_clear(H_GRILLE_CONDENSE);

    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_latest.valid = true;
    s_latest.room_median = med;
    s_latest.room_n = nt;
    memcpy(s_latest.g, r->g, sizeof(r->g));
    xSemaphoreGive(s_mx);
}

static void sampler_task(void *arg)
{
    const int64_t slot_ms = (int64_t)g_cfg.interval_s * 1000;
    int to = 3 * g_cfg.interval_s;
    sup_register(HB_SAMPLER, to < 90 ? 90 : to);
    int mark = (g_cfg.mark && board_mark_gpio() >= 0) ? g_cfg.mark_gpio : -1;
    if (mark >= 0) { gpio_reset_pin(mark); gpio_set_direction(mark, GPIO_MODE_OUTPUT); gpio_set_level(mark, 0); }

    uint32_t seq = 0;
    int64_t last_idx = -1;
    uint32_t jump_gen = timekeep_jump_gen();
    int64_t target = mono_ms() + 2000;
    bool realign = false, missed = false;
    int ok_run = 0;

    for (;;) {
        /* Tentukan target slot berikutnya */
        int64_t ep_ms;
        uint8_t src;
        bool valid = timekeep_get_ms(&ep_ms, &src);
        int64_t now = mono_ms();
        int64_t idx = -1;
        if (valid) {
            idx = ep_ms / slot_ms + 1;
            if (last_idx >= 0 && idx <= last_idx) idx = last_idx + 1;      /* nomor slot tidak boleh mundur */
            target = now + (idx * slot_ms - ep_ms);
        }
        /* Tunggu sampai target, sambil memantau lompatan jam */
        bool recompute = false;
        while ((now = mono_ms()) < target) {
            int64_t w = target - now;
            vTaskDelay(pdMS_TO_TICKS(w > 1000 ? 1000 : (w < 1 ? 1 : w)));
            sup_beat(HB_SAMPLER);
            if (timekeep_jump_gen() != jump_gen) {
                jump_gen = timekeep_jump_gen();
                realign = true;
                /* Koreksi mundur sampai 1 jam: nomor slot tetap tidak boleh mundur, jadi slot yang sudah
                 * tercatat tidak diulang (node menunggu jam menyusul). Koreksi mundur lebih dari 1 jam:
                 * jam lama dianggap salah besar dan nomor slot dihitung ulang dari jam baru. */
                if (timekeep_last_jump_ms() < -3600000LL) last_idx = -1;
                recompute = true;
                break;
            }
        }
        if (recompute) continue;

        int64_t start = mono_ms();
        if (mark >= 0) gpio_set_level(mark, 1);
        record_t r;
        memset(&r, 0, sizeof(r));
        r.boot = nodeinfo_boot();
        r.seq = seq++;
        r.up_ms = start;
        r.lag_ms = (int32_t)(start - target);
        r.cfg = g_cfg.hash;
        valid = timekeep_get_ms(&ep_ms, &src);
        if (valid && idx >= 0) {
            r.t_src = src;
            r.epoch = idx * slot_ms / 1000;
            if (last_idx >= 0 && idx > last_idx + 1 && !realign) missed = true;   /* lompatan maju bukan slot terlewat */
            last_idx = idx;
        } else {
            r.t_src = TSRC_NONE;
            r.rf |= RF_TIME_INVALID;
            if (start - target > slot_ms) missed = true;
        }
        if (realign) { r.rf |= RF_TIME_REALIGN; realign = false; }
        if (missed) {
            r.rf |= RF_SLOT_MISSED;
            if (!health_active(H_DATA_SLOT_MISSED)) health_raise(H_DATA_SLOT_MISSED, "seq %lu", (unsigned long)r.seq);
            missed = false;
            ok_run = 0;
        } else if (++ok_run >= 10) {
            health_clear(H_DATA_SLOT_MISSED);
        }

        read_sensors(&r);
        r.rf |= board_take_cycle_flags();
        mq_rules(&r);
        power_rules(&r);
        if (mark >= 0) gpio_set_level(mark, 0);

        xSemaphoreTake(s_mx, portMAX_DELAY);
        s_latest.heat_s = r.heat_s;
        s_latest.v5d_mv = r.v5d_mv;
        s_latest.v5a_mv = r.v5a_mv;
        s_latest.seq = r.seq;
        xSemaphoreGive(s_mx);

        if (!datalog_submit(&r)) {
            if (!health_active(H_DATA_QUEUE_FULL)) health_raise(H_DATA_QUEUE_FULL, "seq %lu dibuang", (unsigned long)r.seq);
        } else {
            health_clear(H_DATA_QUEUE_FULL);
        }
        sup_beat(HB_SAMPLER);
        if (!valid) target += slot_ms;      /* tanpa jam valid: jadwal mengikuti uptime */
    }
}

void sampler_start(void)
{
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
    uint32_t h;
    bool lost, v;
    nodeinfo_heat_get(&h, &lost, &v);
    if (v) { s_heat_s = h; s_mq_lost = lost; ESP_LOGI(TAG, "heat_s dilanjutkan dari sebelum reset: %lu", (unsigned long)h); }
    for (int i = 0; i < g_cfg.ac_count; i++)
        if (g_cfg.ac[i].grille < 0)
            ESP_LOGI(TAG, "%s tanpa grille: perintah ke AC ini selalu sent_unverified, obs selalu unknown", g_cfg.ac[i].id);
    mq_heater_set(true);
    xTaskCreate(sampler_task, "sampler", 6144, NULL, 7, NULL);
}
