/* Simulasi host tangkapan IR (F1). irraw.c (v1.0.4 atau v1.0.5) di-include langsung dan dijalankan terhadap
 * garis waktu sinyal dari file kode IR di kartu SD. Model RMT RX: satu kali terima per rmt_receive, frame
 * selesai setelah sunyi 20 ms, event berisi simbol frame itu, waktu event = akhir mark terakhir + 20 ms.
 * Yang dibuktikan: logika jendela gabung dan penghitungan jeda di irraw_capture terhadap waktu sinyal nyata.
 * Yang TIDAK dibuktikan: latensi ISR/task, AGC VS1838A, perilaku DMA RMT di ESP32-S3, aplikasi HP. */
#include IRRAW_SRC
#include <assert.h>

/* ---- garis waktu sinyal: segmen LOW (mark) dan HIGH (space) ---- */
typedef struct { int64_t t0; int32_t d; int lvl; } seg_t;
static seg_t s_seg[8192]; static int s_nseg;
static void tl_reset(void) { s_nseg = 0; }
static void tl_add(int64_t t0, const int32_t *dur, int n)
{
    int64_t t = t0;
    if (s_nseg > 0) {                                  /* sunyi di antara tekanan tombol */
        int64_t last = s_seg[s_nseg - 1].t0 + s_seg[s_nseg - 1].d;
        if (t0 > last) s_seg[s_nseg++] = (seg_t){last, (int32_t)(t0 - last), 1};
    }
    for (int i = 0; i < n; i++) { int32_t d = dur[i] > 0 ? dur[i] : -dur[i]; s_seg[s_nseg++] = (seg_t){t, d, dur[i] > 0 ? 0 : 1}; t += d; }
}
static int64_t tl_end(const int32_t *dur, int n, int64_t t0) { int64_t t = t0; for (int i = 0; i < n; i++) t += dur[i] > 0 ? dur[i] : -dur[i]; return t; }

/* ---- model RMT RX ---- */
extern int64_t g_sim_us;
static bool s_armed; static int64_t s_arm_t; static rmt_symbol_word_t *s_buf; static size_t s_bufsyms;
static rmt_rx_done_callback_t s_cb; static void *s_cbctx;
static struct stub_rmt_ch { int rx; } s_txh = {0}, s_rxh = {1};
esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *c, rmt_channel_handle_t *h) { (void)c; *h = &s_txh; return ESP_OK; }
esp_err_t rmt_new_rx_channel(const rmt_rx_channel_config_t *c, rmt_channel_handle_t *h) { (void)c; *h = &s_rxh; return ESP_OK; }
esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t *c, rmt_encoder_handle_t *h) { (void)c; *h = (rmt_encoder_handle_t)1; return ESP_OK; }
esp_err_t rmt_enable(rmt_channel_handle_t h) { (void)h; return ESP_OK; }
esp_err_t rmt_disable(rmt_channel_handle_t h) { if (h->rx) s_armed = false; return ESP_OK; }
esp_err_t rmt_apply_carrier(rmt_channel_handle_t h, const rmt_carrier_config_t *c) { (void)h; (void)c; return ESP_OK; }
esp_err_t rmt_transmit(rmt_channel_handle_t h, rmt_encoder_handle_t e, const void *d, size_t sz, const rmt_transmit_config_t *c) { (void)h; (void)e; (void)d; (void)sz; (void)c; return ESP_OK; }
esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t h, int ms) { (void)h; (void)ms; return ESP_OK; }
esp_err_t rmt_rx_register_event_callbacks(rmt_channel_handle_t h, const rmt_rx_event_callbacks_t *cb, void *ctx) { (void)h; s_cb = cb->on_recv_done; s_cbctx = ctx; return ESP_OK; }
esp_err_t rmt_receive(rmt_channel_handle_t h, void *buf, size_t sz, const rmt_receive_config_t *c)
{ (void)h; (void)c; s_buf = buf; s_bufsyms = sz / sizeof(rmt_symbol_word_t); s_armed = true; s_arm_t = g_sim_us; return ESP_OK; }

/* Frame berikut yang mulai setelah penerima dipasang: indeks segmen awal/akhir dan waktu event */
static bool next_frame(int *i0, int *i1, int64_t *t_done)
{
    if (!s_armed) return false;
    int i = 0;
    while (i < s_nseg && !(s_seg[i].lvl == 0 && s_seg[i].t0 >= s_arm_t)) i++;
    if (i >= s_nseg) return false;
    int j = i;
    while (j + 1 < s_nseg && !(s_seg[j + 1].lvl == 1 && s_seg[j + 1].d >= RX_IDLE_US)) j++;
    if (s_seg[j].lvl == 1) j--;                       /* frame diakhiri mark */
    *i0 = i; *i1 = j; *t_done = s_seg[j].t0 + s_seg[j].d + RX_IDLE_US;
    return true;
}
static void sim_advance(int64_t t)
{
    int i0, i1; int64_t td;
    if (next_frame(&i0, &i1, &td) && td <= t) {
        size_t ns = 0;
        for (int k = i0; k <= i1 && ns < s_bufsyms; k += 2, ns++) {
            s_buf[ns].level0 = 0; s_buf[ns].duration0 = (uint32_t)s_seg[k].d;
            s_buf[ns].level1 = 1; s_buf[ns].duration1 = (k + 1 <= i1) ? (uint32_t)s_seg[k + 1].d : 0;
        }
        s_armed = false;
        int64_t keep = t;
        g_sim_us = td;
        rmt_rx_done_event_data_t ed = { s_buf, ns };
        s_cb(&s_rxh, &ed, s_cbctx);
        g_sim_us = keep > td ? keep : td;
    }
}
UBaseType_t stub_queue_count(QueueHandle_t q);
BaseType_t stub_queue_pop(QueueHandle_t q, void *item);
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t t)
{
    if (stub_queue_count(q)) return stub_queue_pop(q, item);
    int64_t deadline = g_sim_us + (int64_t)t * 1000;
    int i0, i1; int64_t td;
    if (next_frame(&i0, &i1, &td) && td <= deadline) { sim_advance(td); if (stub_queue_count(q)) return stub_queue_pop(q, item); }
    g_sim_us = deadline;
    return pdFALSE;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { sim_advance(g_sim_us); return stub_queue_count(q); }
void vTaskDelay(TickType_t t) { g_sim_us += (int64_t)t * 1000; sim_advance(g_sim_us); }
void esp_rom_delay_us(uint32_t us) { g_sim_us += us; sim_advance(g_sim_us); }
int gpio_get_level(int gpio)
{
    (void)gpio;
    sim_advance(g_sim_us);
    for (int i = 0; i < s_nseg; i++) if (s_seg[i].lvl == 0 && g_sim_us >= s_seg[i].t0 && g_sim_us < s_seg[i].t0 + s_seg[i].d) return 0;
    return 1;
}
void health_raise(hcode_t c, const char *f, ...) { (void)c; (void)f; }
void health_clear(hcode_t c) { (void)c; }
int64_t mono_ms(void);

static int npass, nfail;
#define CHECK(c, msg) do { if (c) npass++; else { nfail++; printf("   GAGAL: %s\n", msg); } } while (0)
static int32_t s_code[IR_MAX_DUR], s_cap[IR_MAX_DUR];

static int load(const char *dir, const char *rel, int32_t *d)
{
    char p[512]; snprintf(p, sizeof(p), "%s/%s", dir, rel);
    int n = 0; uint32_t car;
    esp_err_t e = irraw_load(p, d, IR_MAX_DUR, &n, &car);
    assert(e == ESP_OK);
    return n;
}
static int capture(int timeout_ms, int merge_ms, bool print)
{
    int n = 0; bool over = false;
    esp_err_t e;
#ifdef IR_CAP_MAX_FRAMES
    irraw_cap_info_t info;
    e = irraw_capture_ex(s_cap, IR_MAX_DUR, &n, timeout_ms, merge_ms, &over, &info);
    if (print && e == ESP_OK) {
        printf("      %d frame, selesai=%d:", info.frames, info.end_reason);
        for (int i = 0; i < info.frames && i < IR_CAP_MAX_FRAMES; i++)
            printf(" [%d dur, %.1f ms, jeda %.1f%s]", info.fr[i].n_dur, info.fr[i].len_us / 1000.0, info.fr[i].gap_us / 1000.0, info.fr[i].waited ? ", ditunggu" : "");
        printf("\n");
    }
#else
    (void)merge_ms; (void)print;
    e = irraw_capture(s_cap, IR_MAX_DUR, &n, timeout_ms, &over);
#endif
    return e == ESP_OK ? n : (e == ESP_ERR_TIMEOUT ? -1 : -2);
}
static bool same_as(const int32_t *a, int na, const int32_t *b, int nb) { if (na != nb) return false; for (int i = 0; i < na; i++) if (a[i] != b[i]) return false; return true; }

int main(int argc, char **argv)
{
    const char *dir = argv[1];
    printf("Sumber: %s\n", IRRAW_SRC);
    assert(irraw_init() == ESP_OK);
    struct { const char *f; int expect_new; } files[] = { {"DAIKIN/COOL_25.TXT", 583}, {"DAIKINLIB/COOL_25.TXT", 583}, {"PANASONIC/COOL_25.TXT", 271}, {"DAIKIN/OFF.TXT", 583} };
    for (size_t k = 0; k < sizeof(files) / sizeof(files[0]); k++) {
        int nc = load(dir, files[k].f, s_code);
        tl_reset(); g_sim_us = 10000000LL * (k + 1);
        tl_add(g_sim_us + 300000, s_code, nc);                     /* tombol ditekan 300 ms setelah capture mulai */
        int n = capture(1000, 150, true);
        printf("  %-22s file %d durasi -> tertangkap %d%s\n", files[k].f, nc, n, (n == nc && same_as(s_cap, n, s_code, nc)) ? " (identik dengan file)" : "");
#ifdef IR_CAP_MAX_FRAMES
        CHECK(n == files[k].expect_new && same_as(s_cap, n, s_code, nc), files[k].f);
#else
        (void)files[k].expect_new;
#endif
    }
#ifdef IR_CAP_MAX_FRAMES
    printf("\n  Jendela ir_merge_ms=500 (cara handover 6.6) juga menangkap utuh:\n");
    { int nc = load(dir, "DAIKIN/COOL_25.TXT", s_code); tl_reset(); g_sim_us = 90000000; tl_add(g_sim_us + 300000, s_code, nc);
      int n = capture(1000, 500, true); CHECK(n == nc, "merge 500"); printf("  DAIKIN merge 500 -> %d\n", n); }

    printf("\n  Dua tekanan Daikin berjarak 600 ms: harus jadi dua tangkapan terpisah:\n");
    { int nc = load(dir, "DAIKIN/COOL_25.TXT", s_code); tl_reset(); g_sim_us = 100000000; int64_t t1 = g_sim_us + 200000;
      tl_add(t1, s_code, nc); int64_t t2 = tl_end(s_code, nc, t1) + 600000; tl_add(t2, s_code, nc);
      int n1 = capture(1000, 150, true); int n2 = capture(1000, 150, true);
      printf("  tangkapan 1: %d, tangkapan 2: %d\n", n1, n2); CHECK(n1 == nc && n2 == nc, "dua tekanan terpisah"); }

    printf("\n  Frame kedua mulai 300 ms setelah frame pertama (di luar jendela 150 ms): tidak digabung:\n");
    { int32_t a[] = {9000, -4500, 560, -560, 560}; int32_t b[] = {9000, -4500, 560, -1690, 560};
      tl_reset(); g_sim_us = 110000000; int64_t t1 = g_sim_us + 100000; tl_add(t1, a, 5); tl_add(tl_end(a, 5, t1) + 300000, b, 5);
      int n1 = capture(1000, 150, true); int n2 = capture(1000, 150, true);
      printf("  tangkapan 1: %d, tangkapan 2: %d\n", n1, n2); CHECK(n1 == 5 && n2 == 5, "frame terpisah 300 ms"); }

    printf("\n  Frame kedua mulai 185 ms setelah frame pertama (tepat setelah jendela, tertangkap saat pin dipantau): digabung dan ditandai:\n");
    { int32_t a[] = {9000, -4500, 560, -560, 560}; int32_t b[] = {9000, -4500, 560, -1690, 560, -560, 560, -560, 560};
      tl_reset(); g_sim_us = 120000000; int64_t t1 = g_sim_us + 100000; tl_add(t1, a, 5); tl_add(tl_end(a, 5, t1) + 185000, b, 9);
      irraw_cap_info_t info; int n = 0; bool over;
      irraw_capture_ex(s_cap, IR_MAX_DUR, &n, 1000, 150, &over, &info);
      printf("  %d durasi, %d frame, late=%d\n", n, info.frames, info.late_frames); CHECK(n == 15 && info.late_frames == 1, "frame terlambat ditandai"); }

    printf("\n  Panasonic (403 ms) mulai 900 ms setelah capture dipasang (timeout awal 1000 ms):\n");
    { int nc = load(dir, "PANASONIC/COOL_25.TXT", s_code); tl_reset(); g_sim_us = 130000000; tl_add(g_sim_us + 900000, s_code, nc);
      int n = capture(1000, 150, true); printf("  tertangkap %d\n", n); CHECK(n == nc, "frame yang masih masuk saat timeout awal ditunggu"); }

    printf("\n  Tidak ada sinyal: timeout tanpa menunggu lebih dari 1000 + 25 ms:\n");
    { tl_reset(); g_sim_us = 140000000; int64_t t0 = g_sim_us; int n = capture(1000, 150, false); int64_t el = g_sim_us - t0;
      printf("  hasil %d, waktu %.1f ms\n", n, el / 1000.0); CHECK(n == -1 && el <= 1025000 + 1000, "timeout biasa"); }
    printf("\nHASIL: %d lulus, %d gagal\n", npass, nfail);
#endif
    return nfail ? 1 : 0;
}
