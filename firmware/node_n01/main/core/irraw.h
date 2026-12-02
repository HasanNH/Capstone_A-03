/* irraw.h - rekam dan kirim kode IR mentah lewat RMT (spesifikasi: IR dengan rekaman mentah)
 * Format durasi: bilangan bertanda dalam mikrodetik, positif = mark (carrier ada), negatif = space.
 * Format file (/SYS/IRCAP/CAPnnn.TXT dan /IRCMD/<LIB>/<STATE>.TXT):
 *   # a03 ir v1
 *   carrier=38000
 *   n=<jumlah>
 *   +3500 -1750 +430 -1300 ...   (boleh beberapa baris)
 */
#pragma once
#include "a03.h"

#define IR_MAX_DUR      1400       /* durasi maksimum per tangkapan (multi frame) */
#define IR_CARRIER_DEF  38000
#define IR_MERGE_MS_DEF 150        /* jendela gabung frame default (CONFIG ir_merge_ms, v1.0.5) */
#define IR_FRAME_MAX_MS 1000       /* batas tunggu frame yang masih masuk saat jendela habis (v1.0.5) */
#define IR_CAP_MAX_FRAMES 16       /* rincian frame yang disimpan per tangkapan */

/* Rincian tangkapan untuk P1 (F1, v1.0.5) */
typedef struct {
    int     n_dur;      /* durasi milik frame ini (tanpa durasi jeda pemisah) */
    int     n_sym;      /* simbol RMT yang diterima driver */
    int32_t len_us;     /* panjang frame */
    int32_t gap_us;     /* jeda dari akhir frame sebelumnya ke awal frame ini, 0 untuk frame pertama */
    bool    rx_full;    /* buffer RX penuh: frame bisa terpotong */
    bool    waited;     /* jendela gabung habis saat frame ini masih masuk, lalu ditunggu sampai selesai */
} irraw_frame_t;

enum { IRCAP_END_QUIET = 0, IRCAP_END_BUF_FULL, IRCAP_END_REARM_FAIL, IRCAP_END_FRAME_TOO_LONG };

typedef struct {
    int  frames;                         /* jumlah frame (rincian hanya IR_CAP_MAX_FRAMES pertama) */
    irraw_frame_t fr[IR_CAP_MAX_FRAMES];
    bool rx_dma;
    int  merge_ms;
    int  end_reason;                     /* IRCAP_END_* */
    int  late_frames;                    /* frame dengan jeda lebih dari merge_ms + 20 ms yang ikut tergabung */
} irraw_cap_info_t;

esp_err_t irraw_init(void);
/* Tunggu tombol remote sampai timeout_ms. Frame berikut digabung kalau mulai dalam IR_MERGE_MS_DEF setelah
 * frame sebelumnya dinyatakan selesai (sunyi 20 ms). Frame yang masih masuk saat jendela habis ditunggu sampai
 * selesai, paling lama IR_FRAME_MAX_MS (v1.0.5, F1). */
esp_err_t irraw_capture(int32_t *dur, int max, int *n, int timeout_ms, bool *overflow);
/* Sama, dengan jendela gabung dan rincian per frame (info boleh NULL) */
esp_err_t irraw_capture_ex(int32_t *dur, int max, int *n, int timeout_ms, int merge_ms, bool *overflow, irraw_cap_info_t *info);
bool      irraw_rx_dma(void);                       /* RX memakai DMA (buffer 1024 simbol) */
esp_err_t irraw_send(const int32_t *dur, int n, uint32_t carrier_hz);
esp_err_t irraw_load(const char *path, int32_t *dur, int max, int *n, uint32_t *carrier_hz);
esp_err_t irraw_save(const char *path, const int32_t *dur, int n, uint32_t carrier_hz);
bool      irraw_same(const int32_t *a, int na, const int32_t *b, int nb);
bool      irraw_rx_idle_high(void);                 /* TSOP diam = HIGH */
int       irraw_loopback(void);                     /* kirim pola uji, hitung mark yang tertangkap */
esp_err_t irraw_test_pattern(int duration_ms);      /* pola terlihat di kamera HP (P4) */
