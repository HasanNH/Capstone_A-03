/* supervisor.c - watchdog lunak per task (sampler 3 x interval min 90 s, storage dan net 90 s),
 * status MQTT berkala, baris status konsol, pemantau heap, backlog, ruang SD, laju error I2C. */
#include "supervisor.h"
#include "contract.h"
#include "config.h"
#include "health.h"
#include "nodeinfo.h"
#include "timekeep.h"
#include "wifi_sta.h"
#include "mqtt_link.h"
#include "datalog.h"
#include "sdcard.h"
#include "sampler.h"
#include "net.h"
#include "actuate.h"
#include "board_api.h"
#include "esp_heap_caps.h"
#include "esp_task_wdt.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static const char *TAG = "sup";

static const char *s_hb_name[HB_COUNT] = {"sampler", "storage", "net", "actuate", "wifimgr"};
/* Detak 32 bit (ms sejak boot, berputar 49 hari): baca dan tulis atomik di Xtensa walau task beda core.
 * Sebelumnya int64_t volatile, yang bisa terbaca setengah jadi dan memicu restart palsu. */
static volatile uint32_t s_beat[HB_COUNT];
static int s_timeout_s[HB_COUNT];
static TaskHandle_t s_hb_task[HB_COUNT];
static bool s_mqtt = false;
static volatile bool s_status_req = false;
static volatile uint32_t s_sd_free_mb = 0;
static volatile bool s_sd_free_known = false;

void sup_register(hb_t t, int timeout_s)
{
    if (t >= HB_COUNT) return;
    s_beat[t] = (uint32_t)mono_ms();
    s_hb_task[t] = xTaskGetCurrentTaskHandle();
    s_timeout_s[t] = timeout_s;
}

void sup_beat(hb_t t) { if (t < HB_COUNT) s_beat[t] = (uint32_t)mono_ms(); }
void supervisor_status_now(void) { s_status_req = true; }

size_t supervisor_status_json(char *buf, size_t sz, bool online)
{
    const cfg_t *c = &g_cfg;
    int o = 0;
    sampler_latest_t L;
    sampler_get_latest(&L);
#define A(...) do { if (o < (int)sz) o += snprintf(buf + o, sz - o, __VA_ARGS__); } while (0)
    A("{\"online\":%s,\"node\":\"%s\",\"room\":\"%s\",\"hw\":\"%c\",\"fw\":\"%s\",\"cfg\":\"%08lx\",\"run\":\"%s\",",
      online ? "true" : "false", c->node_id, c->room_id, board_hw_id(), A03_FW_VERSION, (unsigned long)c->hash,
      nodeinfo_safemode() ? "logger" : run_name(c->run));
    A("\"boot\":%lu,\"up_s\":%lld,\"reset\":\"%s\",\"heap\":%u,\"heap_min\":%u,", (unsigned long)nodeinfo_boot(),
      (long long)(mono_ms() / 1000), nodeinfo_reset_str(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
    A("\"net\":%d,\"rssi\":%d,\"wifi_disc\":%lu,\"mqtt_conn\":%lu,\"t_src\":\"%s\",", wifi_profile(), wifi_rssi(),
      (unsigned long)wifi_disc_count(), (unsigned long)mqtt_link_conn_count(), tsrc_name(timekeep_src()));
    int64_t age = timekeep_age_s();
    if (age >= 0) A("\"t_age_s\":%lld,", (long long)age); else A("\"t_age_s\":null,");
    A("\"ntp_n\":%d,\"sd_ok\":%s,", timekeep_sync_count(), datalog_sd_ok() ? "true" : "false");
    if (s_sd_free_known) A("\"sd_free_mb\":%lu,", (unsigned long)s_sd_free_mb); else A("\"sd_free_mb\":null,");
    int64_t bl = net_backlog_s();
    if (bl >= 0) A("\"backlog_s\":%lld,", (long long)bl); else A("\"backlog_s\":null,");
    A("\"seq_w\":%lu,\"seq_s\":%lu,\"mq_heat_s\":%lu,", (unsigned long)datalog_seq_written(),
      (unsigned long)net_seq_sent(), (unsigned long)L.heat_s);
    if (BOARD_HW_CHAR == 'A' && L.v5d_mv >= 0) A("\"v5d_mv\":%ld,\"v5a_mv\":%ld,", (long)L.v5d_mv, (long)L.v5a_mv);
    else A("\"v5d_mv\":null,\"v5a_mv\":null,");
    A("\"ac\":[");
    for (int i = 0; i < c->ac_count; i++)
        A("%s{\"id\":\"%s\",\"state\":\"%s\",\"obs\":\"%s\"}", i ? "," : "", c->ac[i].id, actuate_state_str(i), sampler_ac_obs(i));
    A("],\"worst\":\"%s\",\"err\":", health_worst_str());
    if (o < (int)sz) o += (int)health_err_json(buf + o, sz - o);
    A("}");
#undef A
    return (o < (int)sz) ? (size_t)o : 0;
}

static void publish_status(void)
{
    if (!s_mqtt || !mqtt_link_connected()) return;
    char *b = malloc(1400);
    if (!b) return;
    size_t n = supervisor_status_json(b, 1400, true);
    if (n) mqtt_link_publish(LEAF_STATUS, b, QOS_STATUS, RETAIN_STATUS, 0);
    free(b);
}

static void console_line(void)
{
    sampler_latest_t L;
    sampler_get_latest(&L);
    int64_t bl = net_backlog_s();
    printf("[up %llds] seq=%lu t_src=%s wifi=p%d %ddBm mqtt=%s backlog=%llds sd=%s heap=%uKB worst=%s\n",
           (long long)(mono_ms() / 1000), (unsigned long)L.seq, tsrc_name(timekeep_src()), wifi_profile(), wifi_rssi(),
           mqtt_link_connected() ? "on" : "off", (long long)(bl < 0 ? 0 : bl), datalog_sd_ok() ? "ok" : "GAGAL",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024), health_worst_str());
    /* Sisa stack minimum per task (byte) sejak task dibuat: dasar menilai ukuran stack */
    printf("  stack sisa min:");
    for (int i = 0; i < HB_COUNT; i++)
        if (s_hb_task[i]) printf(" %s=%u", s_hb_name[i], (unsigned)uxTaskGetStackHighWaterMark(s_hb_task[i]));
    /* v1.0.5 (R1): ack queue_full dibentuk di task milik esp-mqtt, jadi sisa stack-nya ikut dipantau */
    TaskHandle_t mq = xTaskGetHandle("mqtt_task");
    if (mq) printf(" mqtt=%u", (unsigned)uxTaskGetStackHighWaterMark(mq));
    printf(" supervisor=%u\n", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (health_worst()) health_print_active();
}

/* C2 (v1.0.4): task klien MQTT milik esp-mqtt tidak punya heartbeat. Kalau klien macet, node bisa
 * terputus selamanya padahal Wi-Fi baik. Aturan restart (nama task di EVENTS.LOG: "mqtt"):
 *   - mode memakai MQTT, Wi-Fi tersambung, MQTT putus terus-menerus >= MQTT_STUCK_S;
 *   - MQTT PERNAH tersambung di boot ini. Kalau belum pernah (port diblokir, broker mati, kredensial
 *     salah), restart tidak menolong, jadi tidak dilakukan. Akibatnya tidak ada restart berulang;
 *   - penyebab terakhir bukan E-MQTT-AUTH (password diganti: restart tidak menolong);
 *   - antrean RAM kosong (record di RAM hilang kalau restart). */
#define MQTT_STUCK_S 3600

static void mqtt_stuck_check(int64_t now)
{
    static int64_t down_since = -1;
    if (!s_mqtt || mqtt_link_connected() || !wifi_connected()) { down_since = -1; return; }
    if (down_since < 0) { down_since = now; return; }
    if (now - down_since < (int64_t)MQTT_STUCK_S * 1000) return;
    if (mqtt_link_conn_count() == 0 || mqtt_link_last_error() == H_MQTT_AUTH || datalog_ramq_count() > 0) return;
    nodeinfo_soft_wdt_restart("mqtt");
}

static void supervisor_task(void *arg)
{
    esp_task_wdt_add(NULL);
    int64_t t_status = 0, t_console = 0, t_heap = 0, t_10min = 0, t_hour = mono_ms();
    int last_worst = -1, last_prof = -1;
    int64_t last_change_pub = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_task_wdt_reset();
        int64_t now = mono_ms();
        uint32_t now32 = (uint32_t)now;
        for (int i = 0; i < HB_COUNT; i++) {
            if (s_timeout_s[i] > 0 && (uint32_t)(now32 - s_beat[i]) > (uint32_t)s_timeout_s[i] * 1000u)
                nodeinfo_soft_wdt_restart(s_hb_name[i]);
        }
        if (now - t_heap > 10000) {
            t_heap = now;
            size_t fr = heap_caps_get_free_size(MALLOC_CAP_8BIT);
            if (fr < 20 * 1024) { if (!health_active(H_SYS_HEAP_LOW)) health_raise(H_SYS_HEAP_LOW, "%u B", (unsigned)fr); }
            else if (fr > 30 * 1024) health_clear(H_SYS_HEAP_LOW);
        }
        if (now - t_10min > 600000 || t_10min == 0) {
            t_10min = now;
            uint64_t tot = 0, fre = 0;
            if (sdcard_info(&tot, &fre)) { s_sd_free_mb = (uint32_t)(fre >> 20); s_sd_free_known = true; }
            int64_t bl = net_backlog_s();
            if (s_mqtt) {
                if (bl > 3600) { if (!health_active(H_MQTT_BACKLOG)) health_raise(H_MQTT_BACKLOG, "%llds", (long long)bl); }
                else if (bl >= 0 && bl < 600) health_clear(H_MQTT_BACKLOG);
            }
        }
        if (now - t_hour > 3600000) { t_hour = now; board_i2c_hourly(); }
        mqtt_stuck_check(now);
        int w = health_worst(), p = wifi_profile();
        if ((w != last_worst || p != last_prof) && now - last_change_pub > 10000) {
            last_worst = w;
            last_prof = p;
            last_change_pub = now;
            s_status_req = true;
        }
        if (s_mqtt && (s_status_req || now - t_status > (int64_t)g_cfg.status_s * 1000)) {
            s_status_req = false;
            t_status = now;
            publish_status();
        }
        if (now - t_console > 60000) { t_console = now; console_line(); }
    }
}

void supervisor_start(bool mqtt_mode)
{
    s_mqtt = mqtt_mode;
    xTaskCreate(supervisor_task, "supervisor", 5120, NULL, 8, NULL);
    ESP_LOGI(TAG, "supervisor mulai (status MQTT %s)", mqtt_mode ? "aktif" : "nonaktif");
}
