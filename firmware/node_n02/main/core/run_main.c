/* run_main.c - Mode 1 Logger, Mode 2 Data + Upload, Mode 3 Full.
 * Tidak ada langkah yang menunggu jaringan: pengukuran langsung mulai walau Wi-Fi belum ada. */
#include "run.h"
#include "config.h"
#include "health.h"
#include "nodeinfo.h"
#include "board_api.h"
#include "datalog.h"
#include "sampler.h"
#include "wifi_sta.h"
#include "net.h"
#include "supervisor.h"
#include "actuate.h"
#include "button.h"

static const char *TAG = "run";

void run_main(run_t mode)
{
    bool safe = nodeinfo_safemode();
    if (safe) {
        mode = RUN_LOGGER;
        ESP_LOGW(TAG, "SAFE MODE: hanya Mode 1 tanpa Wi-Fi dan tanpa aktuasi. Cabut-pasang daya untuk keluar.");
    }
    board_init();
    datalog_start(NULL);
    button_start(NULL, datalog_safe_remove);
    sampler_start();

    bool mqtt = (mode == RUN_NODE || mode == RUN_FULL) && g_cfg.mqtt_uri[0];
    if (!safe) {
        if (config_wifi_enabled()) wifi_start(mode == RUN_LOGGER);   /* logger: Wi-Fi hanya untuk jam (B2) */
        else health_raise(H_WIFI_NOSSID, "wifi1_ssid kosong");
    }
    if ((mode == RUN_NODE || mode == RUN_FULL) && !g_cfg.mqtt_uri[0])
        ESP_LOGW(TAG, "mqtt_uri kosong: data hanya tersimpan di SD");
    if (mode == RUN_FULL && mqtt) actuate_start();    /* sebelum MQTT supaya callback perintah sudah terpasang */
    if (mqtt) net_start(mode == RUN_FULL);
    supervisor_start(mqtt);
    ESP_LOGI(TAG, "berjalan: %s", run_name(mode));
    for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
}
