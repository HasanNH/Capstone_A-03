/* servo.c - LEDC 50 Hz, resolusi 14 bit (sekitar 1,22 us per langkah) */
#include "servo.h"
#include "config.h"
#include "board_api.h"
#include "driver/ledc.h"
#include "driver/gpio.h"

static const char *TAG = "servo";
static bool s_ready = false;
static int s_last = -1;

#define SERVO_TIMER   LEDC_TIMER_1
#define SERVO_CH      LEDC_CHANNEL_1
#define SERVO_RES     LEDC_TIMER_14_BIT
#define SERVO_PERIOD  20000

esp_err_t servo_init(void)
{
    if (s_ready) return ESP_OK;
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = SERVO_RES,
        .timer_num = SERVO_TIMER,
        .freq_hz = 50,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t e = ledc_timer_config(&t);
    if (e != ESP_OK) { ESP_LOGE(TAG, "timer: %s", esp_err_to_name(e)); return e; }
    ledc_channel_config_t c = {
        .gpio_num = PIN_SERVO_PWM,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = SERVO_CH,
        .timer_sel = SERVO_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    e = ledc_channel_config(&c);
    if (e != ESP_OK) { ESP_LOGE(TAG, "channel: %s", esp_err_to_name(e)); return e; }
    s_ready = true;
    return ESP_OK;
}

esp_err_t servo_aim(int us)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (us < g_cfg.servo_min_us) us = g_cfg.servo_min_us;
    if (us > g_cfg.servo_max_us) us = g_cfg.servo_max_us;
    uint32_t duty = (uint32_t)((uint64_t)us * (1u << 14) / SERVO_PERIOD);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, SERVO_CH, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, SERVO_CH);
    vTaskDelay(pdMS_TO_TICKS(25));                /* pulsa target sudah keluar sebelum daya menyala */
    gpio_set_level(PIN_SERVO_EN, 1);
    vTaskDelay(pdMS_TO_TICKS(g_cfg.servo_settle_ms));
    s_last = us;
    return ESP_OK;
}

void servo_release(void)
{
    vTaskDelay(pdMS_TO_TICKS(200));
    gpio_set_level(PIN_SERVO_EN, 0);
    if (s_ready) ledc_stop(LEDC_LOW_SPEED_MODE, SERVO_CH, 0);
}

int servo_last_us(void) { return s_last; }
