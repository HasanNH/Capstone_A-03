/* run_aim.c - P4 Arahkan servo. Servo berpindah ke acN_aim_us bergantian (5 s per posisi) sambil memancarkan
 * pola IR uji yang terlihat di kamera HP. Tekan BOOT singkat = kirim kode OFF milik AC di posisi itu. */
#include "run.h"
#include "config.h"
#include "board_api.h"
#include "irraw.h"
#include "servo.h"
#include "health.h"
#include "button.h"
#include <stdio.h>
#include <stdlib.h>

static volatile bool s_send_off = false;
static void on_short(void) { s_send_off = true; }

static void send_off(int ac)
{
    char path[80];
    snprintf(path, sizeof(path), SD_BASE "/IRCMD/%s/OFF.TXT", g_cfg.ac[ac].lib);
    int32_t *dur = malloc(sizeof(int32_t) * IR_MAX_DUR);
    if (!dur) return;
    int n = 0;
    uint32_t carrier = IR_CARRIER_DEF;
    if (irraw_load(path, dur, IR_MAX_DUR, &n, &carrier) == ESP_OK) {
        irraw_send(dur, n, carrier);
        printf("  >> OFF %s dikirim dari posisi %s. Catat AC mana saja yang ikut mati.\n", g_cfg.ac[ac].lib, g_cfg.ac[ac].id);
    } else {
        health_raise(H_IR_CODE_MISSING, "%s", path);
        printf("  >> %s tidak ada. Jalankan P1 dulu.\n", path);
    }
    free(dur);
}

void run_aim(void)
{
    irraw_init();
    button_start(on_short, NULL);
    if (g_cfg.servo) servo_init();
    if (g_cfg.servo && !board_adapter_present()) {
        printf("PERINGATAN: adaptor tidak terdeteksi, servo dicatu dari +5VA dan mungkin tidak bergerak.\n");
    }
    printf("\n== P4 ARAHKAN SERVO ==\nLihat LED IR lewat kamera HP dari arah tiap AC. Ubah acN_aim_us di CONFIG.TXT sampai tepat.\n"
           "Batas servo %d sampai %d us. Lebarkan 50 us per langkah, berhenti kalau servo berdengung.\n",
           g_cfg.servo_min_us, g_cfg.servo_max_us);
    if (g_cfg.ac_count == 0) { printf("ac_count=0: tidak ada AC untuk diarahkan.\n"); for (;;) vTaskDelay(portMAX_DELAY); }
    static const int32_t burst[] = {30000, -10000, 30000, -10000, 30000};
    for (;;) {
        for (int i = 0; i < g_cfg.ac_count; i++) {
            int us = config_ac_aim_us(i);       /* belum diisi: posisi awal sementara dibagi rata */
            if (g_cfg.servo) servo_aim(us);
            printf("Posisi %s: %d us (lib %s)%s\n", g_cfg.ac[i].id, us, g_cfg.ac[i].lib,
                   g_cfg.ac[i].aim_set ? "" : "  [ac_aim_us belum diisi, posisi awal sementara]");
            int64_t end = mono_ms() + 5000;
            while (mono_ms() < end) {
                if (s_send_off) { s_send_off = false; send_off(i); end = mono_ms() + 5000; }
                irraw_send(burst, sizeof(burst) / sizeof(burst[0]), IR_CARRIER_DEF);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
    }
}
