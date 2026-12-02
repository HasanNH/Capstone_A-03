/* nodeinfo.c */
#include "nodeinfo.h"
#include "health.h"
#include "config.h"
#include "events.h"
#include "esp_attr.h"
#include "esp_rtc_time.h"
#include "esp_core_dump.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "node";

#define KEEP_MAGIC 0xA03C0DE3u
#define F_SELFTEST_ONCE 0x01
#define F_SAFEMODE      0x02
#define F_TIME_VALID    0x04
#define F_SOFT_WDT      0x08
#define F_HEAT_VALID    0x10

typedef struct {
    uint32_t magic;
    uint32_t magic_inv;
    uint32_t flags;
    uint64_t abn_us[3];
    uint32_t heat_s;
    uint32_t mq_lost;
    char     wdt_task[16];
} rtc_keep_t;

static RTC_NOINIT_ATTR rtc_keep_t s_keep;
static esp_reset_reason_t s_reason;
static uint32_t s_boot = 0;
static bool s_bootid_reset = false;
static bool s_was_soft_wdt = false;
static char s_wdt_task[16];

static bool keep_valid(void) { return s_keep.magic == KEEP_MAGIC && s_keep.magic_inv == ~KEEP_MAGIC; }

static void keep_reset(void)
{
    memset(&s_keep, 0, sizeof(s_keep));
    s_keep.magic = KEEP_MAGIC;
    s_keep.magic_inv = ~KEEP_MAGIC;
}

static bool reason_abnormal(esp_reset_reason_t r)
{
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT ||
           r == ESP_RST_BROWNOUT || r == ESP_RST_CPU_LOCKUP;
}

void nodeinfo_early(void)
{
    s_reason = esp_reset_reason();
    if (s_reason == ESP_RST_POWERON || !keep_valid()) keep_reset();

    s_was_soft_wdt = (s_keep.flags & F_SOFT_WDT) != 0;
    if (s_was_soft_wdt) str_copy(s_wdt_task, s_keep.wdt_task, sizeof(s_wdt_task));
    s_keep.flags &= ~F_SOFT_WDT;

    if (reason_abnormal(s_reason) || s_was_soft_wdt) {
        uint64_t now = esp_rtc_get_time_us();
        s_keep.abn_us[0] = s_keep.abn_us[1];
        s_keep.abn_us[1] = s_keep.abn_us[2];
        s_keep.abn_us[2] = now ? now : 1;
        int n = 0;
        for (int i = 0; i < 3; i++) {
            if (s_keep.abn_us[i] && now >= s_keep.abn_us[i] && now - s_keep.abn_us[i] <= 600ULL * 1000000ULL) n++;
        }
        if (n >= 3) s_keep.flags |= F_SAFEMODE;
    }
}

esp_reset_reason_t nodeinfo_reset(void) { return s_reason; }
bool nodeinfo_power_on(void) { return s_reason == ESP_RST_POWERON; }
bool nodeinfo_safemode(void) { return (s_keep.flags & F_SAFEMODE) != 0; }
uint32_t nodeinfo_boot(void) { return s_boot; }

const char *nodeinfo_reset_str(void)
{
    if (s_was_soft_wdt) return "SOFT_WDT";
    switch (s_reason) {
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_USB:       return "USB";
    case ESP_RST_JTAG:      return "JTAG";
    case ESP_RST_CPU_LOCKUP:return "CPU_LOCKUP";
    default:                return "UNKNOWN";
    }
}

static uint32_t read_boot_sd(bool sd_ok, bool *found)
{
    *found = false;
    if (!sd_ok) return 0;
    uint32_t v = 0;
    sd_lock();
    FILE *f = fopen(BOOT_FILE, "r");
    if (f) {
        char line[80];
        if (fgets(line, sizeof(line), f)) {
            char node[20] = "";
            unsigned long boot = 0, crc = 0;
            if (sscanf(line, "%19[^,],%lu,%lx", node, &boot, &crc) == 3) {
                char body[48];
                int n = snprintf(body, sizeof(body), "%s,%lu", node, boot);
                if (crc32_ieee(0, body, n) == (uint32_t)crc && !strcmp(node, g_cfg.node_id)) {
                    v = (uint32_t)boot;
                    *found = true;
                }
            }
        }
        fclose(f);
    }
    sd_unlock();
    return v;
}

static void write_boot_sd(bool sd_ok, uint32_t boot)
{
    if (!sd_ok) return;
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    FILE *f = fopen(BOOT_FILE, "w");
    if (f) {
        char body[48];
        int n = snprintf(body, sizeof(body), "%s,%lu", g_cfg.node_id, (unsigned long)boot);
        fprintf(f, "%s,%08lx\n", body, (unsigned long)crc32_ieee(0, body, n));
        fflush(f);
        fclose(f);
    }
    sd_unlock();
}

void nodeinfo_boot_id(bool sd_ok)
{
    uint32_t nv = 0;
    bool nv_found = false, sd_found = false;
    nvs_handle_t h;
    if (nvs_open("sys", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_get_u32(h, "boot", &nv) == ESP_OK) nv_found = true;
        uint32_t sdv = read_boot_sd(sd_ok, &sd_found);
        uint32_t base = nv > sdv ? nv : sdv;
        s_boot = base + 1;
        nvs_set_u32(h, "boot", s_boot);
        nvs_commit(h);
        nvs_close(h);
    } else {
        uint32_t sdv = read_boot_sd(sd_ok, &sd_found);
        s_boot = sdv + 1;
    }
    write_boot_sd(sd_ok, s_boot);
    s_bootid_reset = !nv_found && !sd_found;
    ESP_LOGI(TAG, "boot=%lu reset=%s", (unsigned long)s_boot, nodeinfo_reset_str());
}

void nodeinfo_raise_reset_codes(void)
{
    if (s_bootid_reset) health_raise(H_SYS_BOOTID_RESET, "boot dimulai lagi dari 1");
    if (s_was_soft_wdt) health_raise(H_SYS_RESET_WDT, "task %s macet", s_wdt_task);
    switch (s_reason) {
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:       health_raise(H_SYS_RESET_WDT, "%s", nodeinfo_reset_str()); break;
    case ESP_RST_PANIC:
    case ESP_RST_CPU_LOCKUP: {
        /* Coredump ke flash (v1.0.4). image_check memeriksa checksum, jadi isi flash lama yang bukan
         * coredump tidak dilaporkan sebagai coredump. Alasan panic ikut ditulis supaya terbaca tanpa laptop. */
        char why[64] = "";
        bool cd = esp_core_dump_image_check() == ESP_OK;
        if (cd && esp_core_dump_get_panic_reason(why, sizeof(why)) != ESP_OK) why[0] = 0;
        health_raise(H_SYS_RESET_PANIC, "%s%s%s%s", nodeinfo_reset_str(), why[0] ? ": " : "", why,
                     cd ? " (coredump di flash, baca dengan idf.py coredump-info)" : "");
        break;
    }
    case ESP_RST_BROWNOUT:  health_raise(H_SYS_RESET_BROWNOUT, "tegangan 3V3 turun"); break;
    default: break;
    }
    if (nodeinfo_safemode()) health_raise(H_SYS_SAFEMODE, "3 reset tidak normal dalam 10 menit");
}

bool nodeinfo_take_selftest_once(void)
{
    bool v = (s_keep.flags & F_SELFTEST_ONCE) != 0;
    s_keep.flags &= ~F_SELFTEST_ONCE;
    return v;
}

void nodeinfo_request_selftest_once(void) { s_keep.flags |= F_SELFTEST_ONCE; }

void nodeinfo_soft_wdt_restart(const char *task_name)
{
    s_keep.flags |= F_SOFT_WDT;
    str_copy(s_keep.wdt_task, task_name, sizeof(s_keep.wdt_task));
    ESP_LOGE(TAG, "watchdog lunak: task %s macet, restart", task_name);
    events_flush(1000);
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

void nodeinfo_heat_get(uint32_t *heat_s, bool *mq_lost, bool *valid)
{
    *valid = (s_keep.flags & F_HEAT_VALID) && !nodeinfo_power_on();
    *heat_s = *valid ? s_keep.heat_s : 0;
    *mq_lost = *valid ? (s_keep.mq_lost != 0) : false;
}

void nodeinfo_heat_set(uint32_t heat_s, bool mq_lost)
{
    s_keep.heat_s = heat_s;
    s_keep.mq_lost = mq_lost ? 1 : 0;
    s_keep.flags |= F_HEAT_VALID;
}

bool nodeinfo_time_marker(void) { return (s_keep.flags & F_TIME_VALID) != 0; }

void nodeinfo_set_time_marker(bool v)
{
    if (v) s_keep.flags |= F_TIME_VALID;
    else s_keep.flags &= ~F_TIME_VALID;
}
