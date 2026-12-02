/* timekeep.c
 * Jam internal selalu dipakai. SNTP (2 server, mode IMMED, tiap 1 jam) mengoreksinya.
 * Kalau NTP belum sinkron 2 menit setelah dapat IP, header Date HTTP dipakai (+-1 s).
 */
#include "timekeep.h"
#include "health.h"
#include "events.h"
#include "config.h"
#include "nodeinfo.h"
#include "wifi_sta.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include <sys/time.h>
#include <time.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "time";

static volatile uint8_t s_src = TSRC_NONE;
static int64_t s_ref_mono_us = 0, s_ref_epoch_us = 0;   /* pasangan acuan untuk mengukur lompatan */
static bool s_have_ref = false;
static volatile uint32_t s_jump_gen = 0;
static volatile int64_t s_last_jump_ms = 0;
static volatile int64_t s_last_sync_mono_ms = -1;
static volatile int s_sync_n = 0;
static volatile int s_ntp_n = 0;
static bool s_sntp_started = false;
static volatile bool s_net_up = false;
static volatile int64_t s_ip_mono_ms = 0;
static int64_t s_last_http_try_ms = -1;
static TaskHandle_t s_task;
static SemaphoreHandle_t s_mx;

/* Sinkron yang diterima dari callback SNTP, diproses di task sendiri */
static volatile bool s_pending = false;
static volatile int64_t s_pend_epoch_us = 0;
static volatile int64_t s_pend_mono_us = 0;

static int64_t now_epoch_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000000LL + tv.tv_usec;
}

void timekeep_init(void)
{
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
    int64_t e = now_epoch_us() / 1000000LL;
    if (nodeinfo_time_marker() && !nodeinfo_power_on() && e > EPOCH_MIN_VALID) {
        s_src = TSRC_KEPT;
        s_ref_mono_us = mono_us();
        s_ref_epoch_us = now_epoch_us();
        s_have_ref = true;
        ESP_LOGI(TAG, "jam terbawa dari sebelum reset (kept)");
    } else {
        s_src = TSRC_NONE;
        nodeinfo_set_time_marker(false);
        health_raise(H_TIME_NONE, "jam belum valid");
    }
}

uint8_t timekeep_src(void) { return s_src; }
bool timekeep_valid(void) { return s_src != TSRC_NONE; }

bool timekeep_get_ms(int64_t *epoch_ms, uint8_t *src)
{
    uint8_t s = s_src;
    if (src) *src = s;
    if (s == TSRC_NONE) { if (epoch_ms) *epoch_ms = 0; return false; }
    if (epoch_ms) *epoch_ms = now_epoch_us() / 1000;
    return true;
}

bool timekeep_get(int64_t *epoch_s, uint8_t *src)
{
    int64_t ms;
    bool v = timekeep_get_ms(&ms, src);
    if (epoch_s) *epoch_s = v ? ms / 1000 : 0;
    return v;
}

uint32_t timekeep_jump_gen(void) { return s_jump_gen; }
int64_t timekeep_last_jump_ms(void) { return rd64(&s_last_jump_ms); }
int timekeep_sync_count(void) { return s_sync_n; }
int timekeep_ntp_sync_count(void) { return s_ntp_n; }

int64_t timekeep_age_s(void)
{
    int64_t t = rd64(&s_last_sync_mono_ms);
    if (t < 0) return -1;
    return (mono_ms() - t) / 1000;
}

/* Dipanggil di konteks task lwIP: hanya mencatat, pemrosesan di timekeep_task */
static void sntp_cb(struct timeval *tv)
{
    wr64(&s_pend_epoch_us, (int64_t)tv->tv_sec * 1000000LL + tv->tv_usec);
    wr64(&s_pend_mono_us, mono_us());
    s_pending = true;
    if (s_task) xTaskNotifyGive(s_task);
}

/* Terapkan hasil sinkron: ukur lompatan relatif terhadap acuan lama, perbarui status */
static void apply_sync(int64_t epoch_us, int64_t mono_at_us, uint8_t src)
{
    uint8_t prev = s_src;
    int64_t jump_ms = 0;
    if (s_have_ref && prev != TSRC_NONE) {
        int64_t expected = s_ref_epoch_us + (mono_at_us - s_ref_mono_us);
        jump_ms = (epoch_us - expected) / 1000;
    }
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_ref_mono_us = mono_at_us;
    s_ref_epoch_us = epoch_us;
    s_have_ref = true;
    s_src = src;
    wr64(&s_last_sync_mono_ms, mono_ms());
    s_sync_n++;
    if (src == TSRC_NTP) s_ntp_n++;
    xSemaphoreGive(s_mx);

    nodeinfo_set_time_marker(true);
    if (prev != TSRC_NONE && (jump_ms > 2000 || jump_ms < -2000)) {
        wr64(&s_last_jump_ms, jump_ms);
        s_jump_gen++;
        health_note(H_TIME_JUMP, "koreksi %lld ms (%s ke %s)", (long long)jump_ms, tsrc_name(prev), tsrc_name(src));
    } else if (prev == TSRC_NONE) {
        s_jump_gen++;          /* sinkron pertama: jadwal disejajarkan ke jam dinding, bukan lompatan */
    }
    char extra[80];
    snprintf(extra, sizeof(extra), "\"epoch\":%lld,\"src\":\"%s\"", (long long)(epoch_us / 1000000LL), tsrc_name(src));
    char det[64];
    snprintf(det, sizeof(det), "src=%s koreksi=%lldms", tsrc_name(src), (long long)jump_ms);
    events_emit(LVL_INFO, "TIME_SYNC", NULL, det, extra);
    health_clear(H_TIME_NONE);
    health_clear(H_TIME_STALE);
    if (src == TSRC_NTP) {
        health_clear(H_TIME_HTTP);
        health_clear(H_TIME_NTP_TIMEOUT);
    }
}

static void try_http(void)
{
    s_last_http_try_ms = mono_ms();
    int status = 0;
    int64_t date = 0;
    bool have_date = false;
    if (wifi_http_probe(&status, &have_date, &date) != ESP_OK || !have_date) {
        ESP_LOGW(TAG, "cadangan HTTP gagal (status %d)", status);
        return;
    }
    if (s_src == TSRC_NTP) return;
    /* Header Date dibulatkan ke bawah ke detik: tambah 500 ms sebagai perkiraan tengah */
    int64_t epoch_us = date * 1000000LL + 500000LL;
    struct timeval tv = { .tv_sec = (time_t)(epoch_us / 1000000LL), .tv_usec = (suseconds_t)(epoch_us % 1000000LL) };
    int64_t mono_at = mono_us();
    settimeofday(&tv, NULL);
    apply_sync(epoch_us, mono_at, TSRC_HTTP);
    health_raise(H_TIME_HTTP, "NTP belum sinkron, jam dari header Date HTTP");
}

static void timekeep_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        if (s_pending) {
            s_pending = false;
            apply_sync(rd64(&s_pend_epoch_us), rd64(&s_pend_mono_us), TSRC_NTP);
        }
        int64_t now = mono_ms();
        if (s_net_up && s_src != TSRC_NTP) {
            int64_t since_ip = now - rd64(&s_ip_mono_ms);
            if (since_ip > 120000 && (s_last_http_try_ms < 0 || now - s_last_http_try_ms > 3600000)) try_http();
            if (since_ip > 600000 && !health_active(H_TIME_NTP_TIMEOUT))
                health_raise(H_TIME_NTP_TIMEOUT, "NTP belum sinkron > 10 menit sejak dapat IP");
        }
        int64_t age = timekeep_age_s();
        bool stale = (age > 86400) || (age < 0 && s_src == TSRC_KEPT && now > 86400000LL);
        if (stale && !health_active(H_TIME_STALE)) health_raise(H_TIME_STALE, "t_age_s=%lld", (long long)age);
    }
}

void timekeep_network_up(void)
{
    s_net_up = true;
    wr64(&s_ip_mono_ms, mono_ms());
    if (!s_task) xTaskCreate(timekeep_task, "timekeep", 6144, NULL, 4, &s_task);
    if (!s_sntp_started) {
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2,
                                    ESP_SNTP_SERVER_LIST(g_cfg.ntp1, g_cfg.ntp2));
        if (!g_cfg.ntp2[0]) cfg.num_of_servers = 1;
        cfg.sync_cb = sntp_cb;
        cfg.smooth_sync = false;          /* IMMED: koreksi langsung dan tercatat (7.1) */
        if (esp_netif_sntp_init(&cfg) == ESP_OK) {
            s_sntp_started = true;
            ESP_LOGI(TAG, "SNTP: %s, %s", g_cfg.ntp1, g_cfg.ntp2);
        } else {
            ESP_LOGE(TAG, "SNTP gagal dimulai");
        }
    } else {
        esp_sntp_restart();               /* sinkron segera setelah tersambung ulang */
    }
}

void timekeep_network_down(void) { s_net_up = false; }
