/* run_ircap.c - P1 Rekam IR. Lulus kalau 3 tangkapan berurutan identik. Tekan BOOT singkat = putar ulang
 * tangkapan terakhir (untuk melihat AC merespons).
 * v1.0.5 (F1): rincian per frame (durasi, simbol, panjang, jeda), status DMA RX, jendela gabung ir_merge_ms. */
#include "run.h"
#include "config.h"
#include "irraw.h"
#include "health.h"
#include "sdcard.h"
#include "button.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int32_t *s_last;
static int s_last_n = 0;
static volatile bool s_replay = false;

static void on_short(void) { s_replay = true; }

static int next_cap_number(void)
{
    char path[64];
    for (int i = 1; i < 1000; i++) {
        snprintf(path, sizeof(path), SD_BASE "/SYS/IRCAP/CAP%03d.TXT", i);
        sd_lock();
        bool ex = file_exists(path);
        sd_unlock();
        if (!ex) return i;
    }
    return 999;
}

static const char *end_str(int r)
{
    switch (r) {
    case IRCAP_END_QUIET:          return "sunyi setelah frame terakhir";
    case IRCAP_END_BUF_FULL:       return "buffer durasi penuh (IR_MAX_DUR)";
    case IRCAP_END_REARM_FAIL:     return "penerima gagal dipasang ulang";
    case IRCAP_END_FRAME_TOO_LONG: return "frame masih masuk setelah batas tunggu";
    default:                       return "?";
    }
}

/* Rincian per frame (F1). Jeda dihitung dari akhir frame sebelumnya ke awal frame ini. */
static void print_frames(const irraw_cap_info_t *in)
{
    printf("  %d frame, jendela %d ms, RX DMA %s, selesai: %s\n", in->frames, in->merge_ms, in->rx_dma ? "ya" : "tidak",
           end_str(in->end_reason));
    printf("    #  durasi  simbol  panjang_ms  jeda_ms  catatan\n");
    int shown = in->frames < IR_CAP_MAX_FRAMES ? in->frames : IR_CAP_MAX_FRAMES;
    for (int i = 0; i < shown; i++) {
        const irraw_frame_t *f = &in->fr[i];
        char gap[16];
        if (i == 0) snprintf(gap, sizeof(gap), "-");
        else snprintf(gap, sizeof(gap), "%.1f", f->gap_us / 1000.0);
        printf("   %2d  %6d  %6d  %10.1f  %7s  %s%s%s\n", i + 1, f->n_dur, f->n_sym, f->len_us / 1000.0, gap,
               f->waited ? "ditunggu: masih masuk saat jendela habis " : "",
               f->rx_full ? "BUFFER RX PENUH " : "",
               (i > 0 && f->gap_us > in->merge_ms * 1000 + 20000) ? "jeda > jendela+20 ms" : "");
    }
    if (in->frames > shown) printf("   ... %d frame lagi tidak dirinci\n", in->frames - shown);
    if (in->late_frames) printf("  PERHATIAN: %d frame tergabung dengan jeda lebih dari jendela. Bisa jadi tombol lain.\n", in->late_frames);
}

void run_ircap(void)
{
    if (irraw_init() != ESP_OK) { printf("IR tidak bisa diinisialisasi\n"); for (;;) vTaskDelay(portMAX_DELAY); }
    button_start(on_short, NULL);
    sd_lock();
    mkdir_p(SD_BASE "/SYS/IRCAP");
    sd_unlock();
    int32_t *cur = malloc(sizeof(int32_t) * IR_MAX_DUR);
    s_last = malloc(sizeof(int32_t) * IR_MAX_DUR);
    if (!cur || !s_last) { printf("memori tidak cukup\n"); for (;;) vTaskDelay(portMAX_DELAY); }
    int same_run = 0;
    printf("\n== P1 REKAM IR ==\nArahkan remote ke penerima IR dari 10-30 cm. Tekan SATU tombol, tunggu hasil, ulangi tombol yang sama 3 kali.\n"
           "Tekan BOOT singkat untuk memutar ulang tangkapan terakhir ke AC.\n"
           "RX: DMA %s. Frame digabung kalau mulai paling lambat %d ms (ir_merge_ms) + 20 ms setelah frame sebelumnya;\n"
           "frame yang masih masuk saat jendela habis ditunggu sampai selesai (maks %d ms).\n",
           irraw_rx_dma() ? "ya (1024 simbol)" : "TIDAK (192 simbol, frame panjang bisa terpotong)", g_cfg.ir_merge_ms, IR_FRAME_MAX_MS);
    for (;;) {
        if (s_replay) {
            s_replay = false;
            if (s_last_n > 0) { printf("Memutar ulang tangkapan terakhir (%d durasi)...\n", s_last_n); irraw_send(s_last, s_last_n, IR_CARRIER_DEF); }
        }
        int n = 0;
        bool over = false;
        irraw_cap_info_t info;
        esp_err_t e = irraw_capture_ex(cur, IR_MAX_DUR, &n, 1000, g_cfg.ir_merge_ms, &over, &info);
        if (e == ESP_ERR_TIMEOUT) continue;
        if (e != ESP_OK || n < 4) { printf("Tangkapan terlalu pendek, ulangi.\n"); continue; }
        int marks = 0;
        int64_t total = 0;
        for (int i = 0; i < n; i++) { if (cur[i] > 0) marks++; total += abs(cur[i]); }
        int num = next_cap_number();
        char path[64];
        snprintf(path, sizeof(path), SD_BASE "/SYS/IRCAP/CAP%03d.TXT", num);
        if (irraw_save(path, cur, n, IR_CARRIER_DEF) != ESP_OK)
            printf("  GAGAL menyimpan %s (kartu SD?). Tangkapan ini hanya ada di RAM.\n", path);
        bool same = irraw_same(cur, n, s_last, s_last_n);
        same_run = same ? same_run + 1 : 1;
        printf("CAP%03d: %d durasi, %d mark, panjang %lld ms%s  ->  %s (%d/3)\n", num, n, marks, (long long)(total / 1000),
               over ? "  [TERPOTONG]" : "", same ? "SAMA" : (s_last_n ? "BEDA" : "pertama"), same_run);
        print_frames(&info);
        if (over) {
            health_note(H_IR_BUF_FULL, "CAP%03d", num);
            printf("  E-IR-BUF-FULL: tangkapan ini terpotong, jangan dipakai.\n");
            same_run = 0;
        }
        if (same_run >= 3 && !over) {
            printf("  LULUS: 3 tangkapan identik. Salin CAP%03d.TXT ke /IRCMD/<LIB>/<STATE>.TXT, misalnya /IRCMD/DAIKIN/COOL_25.TXT.\n"
                   "  Catatan: carrier default 38000 Hz tertulis di file. Ubah baris carrier= kalau remote merek itu memakai frekuensi lain.\n", num);
            same_run = 0;
        }
        memcpy(s_last, cur, sizeof(int32_t) * n);
        s_last_n = n;
    }
}
