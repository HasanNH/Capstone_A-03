/* irraw.c - RMT TX/RX resolusi 1 us. Frame panjang (umum pada Daikin) memakai DMA bila tersedia.
 * v1.0.5 (F1): jendela gabung frame bisa diatur (ir_merge_ms), rincian per frame untuk P1, dan frame yang masih
 * masuk saat jendela habis ditunggu sampai selesai. Sebelumnya jendela 150 ms membatasi jeda + panjang frame
 * berikut, sehingga bagian 3 Daikin (162,5 ms setelah jeda 35,6 ms) selalu terbuang dan tangkapan berhenti di
 * 275 durasi. */
#include "irraw.h"
#include "board_api.h"
#include "health.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_rx.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

static const char *TAG = "ir";

#define RX_SYMS       1024
/* 20 ms tanpa tepi = frame selesai. Jeda antarframe sekitar 10 ms (ada di sebagian protokol AC) tetap
 * tergabung dalam satu tangkapan; jeda yang lebih panjang dipecah dan disambung lagi di irraw_capture,
 * dengan sisa waktu cukup untuk memasang penerima lagi. Batas driver RMT di 1 MHz: 32,767 ms. */
#define RX_IDLE_NS    20000000u
#define RX_IDLE_US    20000
#define RX_MIN_NS     1000u

static rmt_channel_handle_t s_tx, s_rx;
static rmt_encoder_handle_t s_enc;
static rmt_symbol_word_t *s_rxbuf;
static QueueHandle_t s_rxq;
static uint32_t s_carrier = 0;
static bool s_ready = false;
static SemaphoreHandle_t s_mx;
static size_t s_rxsyms = 0;
static bool s_rx_dma = false;

typedef struct { size_t n; int64_t t_us; } rx_evt_t;

static bool IRAM_ATTR rx_done_cb(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *ed, void *ctx)
{
    BaseType_t woken = pdFALSE;
    rx_evt_t ev = { .n = ed->num_symbols, .t_us = esp_timer_get_time() };
    xQueueSendFromISR(s_rxq, &ev, &woken);
    return woken == pdTRUE;
}

static esp_err_t new_tx(bool dma)
{
    rmt_tx_channel_config_t c = {
        .gpio_num = PIN_IR_TX,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 1000000,
        .mem_block_symbols = dma ? 1024 : 48,
        .trans_queue_depth = 4,
        .flags = { .invert_out = 0, .with_dma = dma ? 1 : 0 },
    };
    return rmt_new_tx_channel(&c, &s_tx);
}

static esp_err_t new_rx(bool dma)
{
    rmt_rx_channel_config_t c = {
        .gpio_num = PIN_IR_RX,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 1000000,
        .mem_block_symbols = dma ? RX_SYMS : 192,
        .flags = { .invert_in = 0, .with_dma = dma ? 1 : 0 },
    };
    return rmt_new_rx_channel(&c, &s_rx);
}

static esp_err_t set_carrier(uint32_t hz)
{
    if (hz == s_carrier) return ESP_OK;
    rmt_carrier_config_t cc = { .frequency_hz = hz, .duty_cycle = 0.33f, .flags = { .polarity_active_low = 0 } };
    rmt_disable(s_tx);
    esp_err_t e = rmt_apply_carrier(s_tx, &cc);
    rmt_enable(s_tx);
    if (e == ESP_OK) s_carrier = hz;
    return e;
}

esp_err_t irraw_init(void)
{
    if (s_ready) return ESP_OK;
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
    esp_err_t e = new_tx(true);
    if (e != ESP_OK) { ESP_LOGW(TAG, "TX tanpa DMA"); e = new_tx(false); }
    if (e != ESP_OK) { health_raise(H_IR_TX_FAIL, "TX: %s", esp_err_to_name(e)); return e; }
    rmt_copy_encoder_config_t ec = {};
    ESP_ERROR_CHECK(rmt_new_copy_encoder(&ec, &s_enc));
    ESP_ERROR_CHECK(rmt_enable(s_tx));
    set_carrier(IR_CARRIER_DEF);

    bool rx_dma = true;
    e = new_rx(true);
    if (e != ESP_OK) { ESP_LOGW(TAG, "RX tanpa DMA, frame panjang bisa terpotong"); rx_dma = false; e = new_rx(false); }
    if (e != ESP_OK) { ESP_LOGE(TAG, "RX: %s", esp_err_to_name(e)); return e; }
    s_rxsyms = rx_dma ? RX_SYMS : 192;
    s_rx_dma = rx_dma;
    s_rxbuf = heap_caps_calloc(1, s_rxsyms * sizeof(rmt_symbol_word_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_rxq = xQueueCreate(4, sizeof(rx_evt_t));
    if (!s_rxbuf || !s_rxq) return ESP_ERR_NO_MEM;
    rmt_rx_event_callbacks_t cbs = { .on_recv_done = rx_done_cb };
    ESP_ERROR_CHECK(rmt_rx_register_event_callbacks(s_rx, &cbs, NULL));
    ESP_ERROR_CHECK(rmt_enable(s_rx));
    s_ready = true;
    return ESP_OK;
}

static esp_err_t arm_rx(void)
{
    rmt_receive_config_t rc = { .signal_range_min_ns = RX_MIN_NS, .signal_range_max_ns = RX_IDLE_NS };
    return rmt_receive(s_rx, s_rxbuf, s_rxsyms * sizeof(rmt_symbol_word_t), &rc);
}

static void abort_rx(void)
{
    rmt_disable(s_rx);
    rmt_enable(s_rx);
    xQueueReset(s_rxq);
}

/* Ubah simbol RMT ke durasi bertanda. TSOP aktif LOW: level 0 = mark. */
static int convert(const rmt_symbol_word_t *s, size_t ns, int32_t *dur, int max, int n, int64_t *frame_us)
{
    int64_t sum = 0;
    for (size_t i = 0; i < ns; i++) {
        uint32_t d[2] = { s[i].duration0, s[i].duration1 };
        uint32_t l[2] = { s[i].level0, s[i].level1 };
        for (int h = 0; h < 2; h++) {
            if (d[h] == 0) goto done;
            int32_t v = (l[h] == 0) ? (int32_t)d[h] : -(int32_t)d[h];
            sum += d[h];
            if (n > 0 && ((dur[n - 1] > 0) == (v > 0))) dur[n - 1] += v;    /* gabungkan level sama */
            else if (n < max) dur[n++] = v;
            else return -1;
        }
    }
done:
    if (n > 0 && dur[n - 1] < 0) { sum += dur[n - 1]; n--; }          /* buang space penutup */
    if (frame_us) *frame_us = sum;
    return n;
}

bool irraw_rx_dma(void) { return s_rx_dma; }

/* Apakah sinyal IR sedang masuk? Di dalam satu frame selalu ada tepi paling lambat tiap RX_IDLE_US (kalau tidak,
 * RMT sudah menutup frame itu dan event-nya masuk antrean). Jadi pin dipantau RX_IDLE_US + 5 ms: level LOW (mark)
 * atau event baru berarti sinyal masih masuk. Sibuk-tunggu paling lama 25 ms, hanya dipakai saat menangkap (P1). */
static bool rx_line_active(void)
{
    int64_t end = esp_timer_get_time() + RX_IDLE_US + 5000;
    while (esp_timer_get_time() < end) {
        if (gpio_get_level(PIN_IR_RX) == 0) return true;
        if (uxQueueMessagesWaiting(s_rxq) > 0) return true;
        esp_rom_delay_us(20);
    }
    return false;
}

/* Tunggu event frame selesai sampai wait_ms. Kalau waktu habis tapi sinyal masih masuk, frame itu ditunggu
 * sampai selesai, paling lama IR_FRAME_MAX_MS. *waited = penantian tambahan itu terjadi. */
static bool wait_frame(rx_evt_t *ev, int wait_ms, bool *waited, bool *too_long)
{
    *waited = false;
    *too_long = false;
    if (xQueueReceive(s_rxq, ev, pdMS_TO_TICKS(wait_ms)) == pdTRUE) return true;
    if (!rx_line_active()) return false;
    *waited = true;
    if (xQueueReceive(s_rxq, ev, pdMS_TO_TICKS(IR_FRAME_MAX_MS)) == pdTRUE) return true;
    *too_long = true;
    return false;
}

esp_err_t irraw_capture_ex(int32_t *dur, int max, int *n_out, int timeout_ms, int merge_ms, bool *overflow,
                           irraw_cap_info_t *info)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (merge_ms <= 0) merge_ms = IR_MERGE_MS_DEF;
    *overflow = false;
    *n_out = 0;
    if (info) {
        memset(info, 0, sizeof(*info));
        info->rx_dma = s_rx_dma;
        info->merge_ms = merge_ms;
    }
    xSemaphoreTake(s_mx, portMAX_DELAY);
    xQueueReset(s_rxq);
    esp_err_t e = arm_rx();
    if (e != ESP_OK) { xSemaphoreGive(s_mx); return e; }
    rx_evt_t ev;
    bool waited = false, too_long = false;
    if (!wait_frame(&ev, timeout_ms, &waited, &too_long)) {
        abort_rx();
        xSemaphoreGive(s_mx);
        return ESP_ERR_TIMEOUT;
    }
    int n = 0;
    int64_t prev_cb = 0;
    int end_reason = IRCAP_END_QUIET;
    for (;;) {
        bool full = ev.n >= s_rxsyms;
        if (full) *overflow = true;
        int gap_idx = -1;
        if (n > 0 && n < max) { gap_idx = n; dur[n++] = -RX_IDLE_US; }   /* tempat jeda antarframe */
        int64_t frame_us = 0;
        int before = n;
        int r = convert(s_rxbuf, ev.n, dur, max, n, &frame_us);
        if (r < 0) { *overflow = true; r = max; }
        n = r;
        int64_t gap = 0;
        if (n == before && gap_idx >= 0) n = gap_idx;                  /* frame kosong: buang tempat jeda */
        else if (gap_idx >= 0) {
            gap = ev.t_us - prev_cb - frame_us;                        /* lihat penjelasan di irraw.h */
            if (gap < RX_IDLE_US) gap = RX_IDLE_US;
            if (gap > 2000000) gap = 2000000;
            dur[gap_idx] = -(int32_t)gap;
        }
        if (info && n > before) {
            if (info->frames < IR_CAP_MAX_FRAMES) {
                irraw_frame_t *f = &info->fr[info->frames];
                f->n_dur = n - before;
                f->n_sym = (int)ev.n;
                f->len_us = (int32_t)frame_us;
                f->gap_us = (int32_t)gap;
                f->rx_full = full;
                f->waited = waited;
            }
            info->frames++;
            if (gap > (int64_t)merge_ms * 1000 + RX_IDLE_US) info->late_frames++;
        }
        prev_cb = ev.t_us;
        if (*overflow && n >= max) { end_reason = IRCAP_END_BUF_FULL; break; }
        if (arm_rx() != ESP_OK) { end_reason = IRCAP_END_REARM_FAIL; break; }
        if (!wait_frame(&ev, merge_ms, &waited, &too_long)) {
            end_reason = too_long ? IRCAP_END_FRAME_TOO_LONG : IRCAP_END_QUIET;
            break;
        }
    }
    abort_rx();
    xSemaphoreGive(s_mx);
    if (info) info->end_reason = end_reason;
    *n_out = n;
    return n > 0 ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

esp_err_t irraw_capture(int32_t *dur, int max, int *n_out, int timeout_ms, bool *overflow)
{
    return irraw_capture_ex(dur, max, n_out, timeout_ms, IR_MERGE_MS_DEF, overflow, NULL);
}

esp_err_t irraw_send(const int32_t *dur, int n, uint32_t carrier_hz)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (n <= 0) return ESP_ERR_INVALID_ARG;
    /* Hitung jumlah setengah simbol (durasi > 32767 us dipecah) */
    int halves = 0;
    for (int i = 0; i < n; i++) halves += (abs(dur[i]) + 32766) / 32767;
    halves += 2;
    int nsym = (halves + 1) / 2;
    rmt_symbol_word_t *sym = calloc(nsym, sizeof(rmt_symbol_word_t));
    if (!sym) return ESP_ERR_NO_MEM;
    int h = 0;
#define PUT(level, d) do { \
        if (h & 1) { sym[h / 2].level1 = (level); sym[h / 2].duration1 = (d); } \
        else       { sym[h / 2].level0 = (level); sym[h / 2].duration0 = (d); } \
        h++; } while (0)
    for (int i = 0; i < n; i++) {
        uint32_t rem = (uint32_t)abs(dur[i]);
        uint32_t lvl = dur[i] > 0 ? 1 : 0;
        while (rem > 0) {
            uint32_t d = rem > 32767 ? 32767 : rem;
            PUT(lvl, d);
            rem -= d;
        }
    }
    PUT(0, 1000);                          /* sunyi penutup */
    if (h & 1) PUT(0, 100);
#undef PUT
    xSemaphoreTake(s_mx, portMAX_DELAY);
    esp_err_t e = set_carrier(carrier_hz ? carrier_hz : IR_CARRIER_DEF);
    rmt_transmit_config_t tc = { .loop_count = 0, .flags = { .eot_level = 0 } };
    if (e == ESP_OK) e = rmt_transmit(s_tx, s_enc, sym, (size_t)(h / 2) * sizeof(rmt_symbol_word_t), &tc);
    if (e == ESP_OK) e = rmt_tx_wait_all_done(s_tx, 2000);
    xSemaphoreGive(s_mx);
    free(sym);
    if (e != ESP_OK) health_raise(H_IR_TX_FAIL, "%s", esp_err_to_name(e));
    else health_clear(H_IR_TX_FAIL);
    return e;
}

esp_err_t irraw_load(const char *path, int32_t *dur, int max, int *n, uint32_t *carrier_hz)
{
    *n = 0;
    *carrier_hz = IR_CARRIER_DEF;
    sd_lock();
    FILE *f = fopen(path, "r");
    if (!f) { sd_unlock(); return ESP_ERR_NOT_FOUND; }
    char line[256];
    bool over = false;
    while (fgets(line, sizeof(line), f)) {
        str_trim(line);
        if (!line[0] || line[0] == '#') continue;
        if (!strncmp(line, "carrier=", 8)) { *carrier_hz = (uint32_t)strtoul(line + 8, NULL, 10); continue; }
        if (!strncmp(line, "n=", 2)) continue;
        char *p = line;
        while (*p) {
            while (*p == ' ' || *p == '\t' || *p == ',') p++;
            if (!*p) break;
            char *end;
            long v = strtol(p, &end, 10);
            if (end == p) break;
            if (*n < max) dur[(*n)++] = (int32_t)v;
            else over = true;
            p = end;
        }
    }
    fclose(f);
    sd_unlock();
    if (*carrier_hz < 20000 || *carrier_hz > 60000) *carrier_hz = IR_CARRIER_DEF;
    if (over) {                                /* jangan kirim kode yang terpotong diam-diam */
        ESP_LOGE(TAG, "%s lebih dari %d durasi, tidak dipakai", path, max);
        return ESP_ERR_INVALID_SIZE;
    }
    return *n > 0 ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

esp_err_t irraw_save(const char *path, const int32_t *dur, int n, uint32_t carrier_hz)
{
    sd_lock();
    FILE *f = fopen(path, "w");
    if (!f) { sd_unlock(); return ESP_FAIL; }
    fprintf(f, "# a03 ir v1\ncarrier=%lu\nn=%d\n", (unsigned long)carrier_hz, n);
    for (int i = 0; i < n; i++) fprintf(f, "%+ld%s", (long)dur[i], ((i + 1) % 16 == 0 || i == n - 1) ? "\n" : " ");
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    sd_unlock();
    return ESP_OK;
}

bool irraw_same(const int32_t *a, int na, const int32_t *b, int nb)
{
    if (na != nb || na == 0) return false;
    for (int i = 0; i < na; i++) {
        if ((a[i] > 0) != (b[i] > 0)) return false;
        int32_t x = abs(a[i]), y = abs(b[i]);
        int32_t tol = x > 5000 ? x / 4 : (x / 5 > 150 ? x / 5 : 150);
        if (abs(x - y) > tol) return false;
    }
    return true;
}

bool irraw_rx_idle_high(void) { return gpio_get_level(PIN_IR_RX) == 1; }

int irraw_loopback(void)
{
    if (!s_ready) return -1;
    static const int32_t pat[] = {600, -600, 600, -600, 600, -600, 600, -600, 600, -600,
                                  600, -600, 600, -600, 600, -600, 600, -600, 600};
    xSemaphoreTake(s_mx, portMAX_DELAY);
    xQueueReset(s_rxq);
    arm_rx();
    xSemaphoreGive(s_mx);
    irraw_send(pat, sizeof(pat) / sizeof(pat[0]), IR_CARRIER_DEF);
    rx_evt_t ev;
    int marks = 0;
    if (xQueueReceive(s_rxq, &ev, pdMS_TO_TICKS(200)) == pdTRUE) {
        int32_t tmp[64];
        int n = convert(s_rxbuf, ev.n, tmp, 64, 0, NULL);
        for (int i = 0; i < n; i++) if (tmp[i] > 0) marks++;
    }
    xSemaphoreTake(s_mx, portMAX_DELAY);
    abort_rx();
    xSemaphoreGive(s_mx);
    return marks;
}

esp_err_t irraw_test_pattern(int duration_ms)
{
    static const int32_t burst[] = {30000, -10000, 30000, -10000, 30000, -10000, 30000};
    int64_t end = mono_ms() + duration_ms;
    esp_err_t e = ESP_OK;
    while (mono_ms() < end && e == ESP_OK) {
        e = irraw_send(burst, sizeof(burst) / sizeof(burst[0]), IR_CARRIER_DEF);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return e;
}
