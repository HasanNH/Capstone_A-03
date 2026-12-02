/* led.c */
#include "led.h"
#include "config.h"
#include "health.h"
#include "nodeinfo.h"
#include "board_api.h"
#include "driver/gpio.h"
#include "led_strip.h"

static const char *TAG = "led";
static int s_type = LED_OFF;
static led_strip_handle_t s_strip = NULL;
static volatile bool s_sd_safe = false, s_test = false, s_halt = false;
static volatile int s_flash_ms = 0;
static volatile uint8_t s_fr, s_fg, s_fb;
static TaskHandle_t s_task;

#define BRIGHT 24

static void set_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (s_type == LED_WS2812 && s_strip) {
        if (r | g | b) led_strip_set_pixel(s_strip, 0, r, g, b);
        else led_strip_clear(s_strip);
        led_strip_refresh(s_strip);
    } else if (s_type == LED_PLAIN) {
        gpio_set_level(PIN_LED, (r | g | b) ? 1 : 0);
    }
}

void led_init(int type)
{
    s_type = type;
    if (type == LED_WS2812) {
        led_strip_config_t sc = {
            .strip_gpio_num = PIN_LED,
            .max_leds = 1,
            .led_model = LED_MODEL_WS2812,
            .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
            .flags = { .invert_out = false },
        };
        led_strip_rmt_config_t rc = {
            .clk_src = RMT_CLK_SRC_DEFAULT,
            .resolution_hz = 10 * 1000 * 1000,
            .mem_block_symbols = 48,
            .flags = { .with_dma = false },
        };
        if (led_strip_new_rmt_device(&sc, &rc, &s_strip) != ESP_OK) {
            ESP_LOGW(TAG, "WS2812 gagal diinisialisasi, LED dimatikan");
            s_type = LED_OFF;
            s_strip = NULL;
        }
    } else if (type == LED_PLAIN) {
        gpio_reset_pin(PIN_LED);
        gpio_set_direction(PIN_LED, GPIO_MODE_OUTPUT);
        gpio_set_level(PIN_LED, 0);
    }
}

void led_set_sd_safe(bool on) { s_sd_safe = on; }
void led_set_test(bool on) { s_test = on; }
void led_set_halt(bool on) { s_halt = on; }

void led_flash(uint8_t r, uint8_t g, uint8_t b, int ms)
{
    s_fr = r; s_fg = g; s_fb = b;
    s_flash_ms = ms;
    if (s_task) xTaskNotifyGive(s_task);
}

/* n kedip dalam satu periode */
static void blink_n(int n, uint8_t r, uint8_t g, uint8_t b, int period_ms)
{
    int used = 0;
    for (int i = 0; i < n; i++) {
        set_rgb(r, g, b);
        vTaskDelay(pdMS_TO_TICKS(150));
        set_rgb(0, 0, 0);
        vTaskDelay(pdMS_TO_TICKS(250));
        used += 400;
        if (s_flash_ms || s_sd_safe || s_test) return;
    }
    int rest = period_ms - used;
    while (rest > 0) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(rest > 200 ? 200 : rest))) return;
        rest -= 200;
        if (s_sd_safe || s_test) return;
    }
}

static void led_task(void *arg)
{
    set_rgb(BRIGHT, BRIGHT, BRIGHT);          /* tanda boot: menyala 2 s */
    vTaskDelay(pdMS_TO_TICKS(2000));
    set_rgb(0, 0, 0);
    int test_phase = 0;
    for (;;) {
        if (s_flash_ms) {
            int ms = s_flash_ms;
            s_flash_ms = 0;
            set_rgb(s_fr, s_fg, s_fb);
            vTaskDelay(pdMS_TO_TICKS(ms));
            set_rgb(0, 0, 0);
            continue;
        }
        if (s_halt) { blink_n(6, BRIGHT, 0, 0, 5000); continue; }
        if (nodeinfo_safemode()) {
            set_rgb(BRIGHT, 0, 0); vTaskDelay(pdMS_TO_TICKS(100));
            set_rgb(0, 0, 0); vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (s_sd_safe) { set_rgb(0, 0, BRIGHT); vTaskDelay(pdMS_TO_TICKS(300)); continue; }
        if (s_test) {
            static const uint8_t c[3][3] = {{BRIGHT, 0, 0}, {0, BRIGHT, 0}, {0, 0, BRIGHT}};
            set_rgb(c[test_phase][0], c[test_phase][1], c[test_phase][2]);
            test_phase = (test_phase + 1) % 3;
            vTaskDelay(pdMS_TO_TICKS(700));
            continue;
        }
        int area = health_fail_area();
        if (area) { blink_n(area, BRIGHT, 0, 0, 5000); continue; }
        if (health_worst() == 1) { blink_n(2, BRIGHT, BRIGHT / 2, 0, 10000); continue; }
        blink_n(1, 0, BRIGHT, 0, 10000);
    }
}

void led_start(void)
{
    if (s_task || s_type == LED_OFF) return;
    xTaskCreate(led_task, "led", 3072, NULL, 2, &s_task);
}
