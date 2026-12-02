/* sdcard.c */
#include "sdcard.h"
#include "board_api.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"

static const char *TAG = "sd";
static sdmmc_card_t *s_card = NULL;
static bool s_bus_ok = false;
static volatile bool s_ok = false;
static volatile bool s_removed = false;

esp_err_t sdcard_mount(void)
{
    if (s_ok) return ESP_OK;
    if (s_removed) return ESP_ERR_INVALID_STATE;
    esp_err_t e;
    if (!s_bus_ok) {
        spi_bus_config_t bus = {
            .mosi_io_num = PIN_SD_MOSI,
            .miso_io_num = PIN_SD_MISO,
            .sclk_io_num = PIN_SD_SCK,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
            .max_transfer_sz = 4096,
        };
        e = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
        if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(e));
            return e;
        }
        s_bus_ok = true;
    }
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.max_freq_khz = 10000;      /* 10 MHz: cukup untuk 1 baris per 30 s, lebih toleran kabel PCB bolong */
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = PIN_SD_CS;
    slot.host_id = SPI2_HOST;
    esp_vfs_fat_mount_config_t mc = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 16 * 1024,
        .disk_status_check_enable = false,
        .use_one_fat = false,
    };
    sd_lock();
    e = esp_vfs_fat_sdspi_mount(SD_BASE, &host, &slot, &mc, &s_card);
    sd_unlock();
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "mount gagal: %s", esp_err_to_name(e));
        s_card = NULL;
        return e;
    }
    s_ok = true;
    ESP_LOGI(TAG, "SD ter-mount (%s)", s_card->cid.name);
    return ESP_OK;
}

void sdcard_unmount(void)
{
    sd_lock();
    if (s_card) esp_vfs_fat_sdcard_unmount(SD_BASE, s_card);
    s_card = NULL;
    s_ok = false;
    sd_unlock();
}

bool sdcard_ok(void) { return s_ok; }

bool sdcard_info(uint64_t *total_bytes, uint64_t *free_bytes)
{
    if (!s_ok) return false;
    sd_lock();
    esp_err_t e = esp_vfs_fat_info(SD_BASE, total_bytes, free_bytes);
    sd_unlock();
    return e == ESP_OK;
}

void sdcard_mark_removed(void) { s_removed = true; }
void sdcard_clear_removed(void) { s_removed = false; }
bool sdcard_removed(void) { return s_removed; }
