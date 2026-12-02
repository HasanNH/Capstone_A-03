/* button.c */
#include "button.h"
#include "board_api.h"
#include "nodeinfo.h"
#include "sdcard.h"
#include "events.h"
#include "led.h"
#include "driver/gpio.h"

static const char *TAG = "btn";
static button_cb_t s_short, s_remove;

static void default_remove(void)
{
    sdcard_unmount();
    sdcard_mark_removed();
    events_sd_enable(false);
    led_set_sd_safe(true);
    ESP_LOGW(TAG, "SD aman dicabut. Pasang lagi lalu tekan RST.");
}

static void button_task(void *arg)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    /* Tunggu tombol dilepas dulu (misalnya masih tertekan sejak boot) */
    while (gpio_get_level(PIN_BOOT) == 0) vTaskDelay(pdMS_TO_TICKS(50));
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        if (gpio_get_level(PIN_BOOT) != 0) continue;
        int64_t t0 = mono_ms();
        bool fb3 = false;
        while (gpio_get_level(PIN_BOOT) == 0) {
            int64_t held = mono_ms() - t0;
            if (held >= 3000 && !fb3) { fb3 = true; led_flash(0, 0, 24, 300); }
            if (held >= 10000) {
                ESP_LOGW(TAG, "BOOT 10 s: reboot ke Langkah 0");
                led_flash(24, 24, 24, 500);
                nodeinfo_request_selftest_once();
                events_flush(1000);
                vTaskDelay(pdMS_TO_TICKS(600));
                esp_restart();
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        int64_t held = mono_ms() - t0;
        if (held < 50) continue;                       /* pantulan */
        if (held < 1000) { if (s_short) s_short(); }
        else if (held >= 3000) { ESP_LOGW(TAG, "BOOT 3 s: aman cabut SD"); s_remove(); }
    }
}

void button_start(button_cb_t short_press, button_cb_t safe_remove)
{
    s_short = short_press;
    s_remove = safe_remove ? safe_remove : default_remove;
    xTaskCreate(button_task, "button", 3072, NULL, 3, NULL);
}
