/*
 * app_main.c - firmware node A-03 (ESP-IDF v6.1, ESP32-S3 SuperMini)
 * Urutan boot (spesifikasi 3): output aman, baca CONFIG.TXT, impor SECRET.TXT, cek hw,
 * boot_id dari NVS dan SD, lalu jalankan langkah sesuai run=.
 */
#include "a03.h"
#include "board_api.h"
#include "config.h"
#include "secret.h"
#include "health.h"
#include "events.h"
#include "nodeinfo.h"
#include "timekeep.h"
#include "sdcard.h"
#include "led.h"
#include "selftest.h"
#include "run.h"
#include "nvs_flash.h"
#include <stdio.h>

static const char *TAG = "main";

static void nvs_init(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS diformat ulang: kredensial dari SECRET.TXT perlu diimpor lagi");
        nvs_flash_erase();
        e = nvs_flash_init();
    }
    if (e != ESP_OK) ESP_LOGE(TAG, "NVS gagal: %s", esp_err_to_name(e));
}

void app_main(void)
{
    board_safe_outputs();                 /* MQ_EN, SERVO_EN, SERVO_PWM, IR LED mati */
    nodeinfo_early();
    nvs_init();
    health_init();
    events_init();

    bool sd = sdcard_mount() == ESP_OK;
    events_sd_enable(sd);
    config_load(sd);
    secret_import(sd);
    config_apply_secrets();
    nodeinfo_boot_id(sd);
    timekeep_init();
    events_boot_ready();                  /* event config/SECRET yang ditahan ditulis dengan nomor boot yang benar */
    led_init(g_cfg.led);
    led_start();

    printf("\n==== A-03 node fw %s  hw=%c  boot=%lu  reset=%s ====\n", A03_FW_VERSION, board_hw_id(),
           (unsigned long)nodeinfo_boot(), nodeinfo_reset_str());
    config_print();
    nodeinfo_raise_reset_codes();
    if (!sd) health_raise(H_SD_MOUNT, "SD tidak ter-mount saat boot");
    char det[96];
    snprintf(det, sizeof(det), "reset=%s fw=%s cfg=%08lx run=%s", nodeinfo_reset_str(), A03_FW_VERSION,
             (unsigned long)g_cfg.hash, run_name(g_cfg.run));
    events_emit(LVL_INFO, "BOOT", NULL, det, NULL);

    if (g_cfg.hw_missing || g_cfg.hw[0] != BOARD_HW_CHAR) {
        health_raise(H_CFG_HW_MISMATCH, "config hw=%s, firmware hw=%c", g_cfg.hw_missing ? "(kosong)" : g_cfg.hw, BOARD_HW_CHAR);
        printf("BERHENTI: hw di CONFIG.TXT tidak cocok dengan firmware varian %c. Flash zip yang benar atau perbaiki hw=.\n",
               BOARD_HW_CHAR);
        led_set_halt(true);
        for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
    }

    if (nodeinfo_take_selftest_once()) run_selftest(true);
    if (nodeinfo_safemode()) run_main(RUN_LOGGER);

    switch (g_cfg.run) {
    case RUN_SELFTEST: run_selftest(false); break;
    case RUN_LOGGER:   run_main(RUN_LOGGER); break;
    case RUN_NODE:     run_main(RUN_NODE); break;
    case RUN_FULL:     run_main(RUN_FULL); break;
    case RUN_IRCAP:    run_ircap(); break;
    case RUN_COLOC:    run_coloc(); break;
    case RUN_GRILLE:   run_grille(); break;
    case RUN_AIM:      run_aim(); break;
    case RUN_MQTEST:   run_mqtest(); break;
    case RUN_DIAG:     run_diag(); break;
    }
    for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
}
