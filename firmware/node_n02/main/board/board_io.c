/* board_io.c - VARIAN B: dua bus I2C (GPIO4/5 dan GPIO43/44), ADC1 internal untuk MQ135 */
#include "board_api.h"
#include "config.h"
#include "health.h"
#include "sht31.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_rom_sys.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static const char *TAG = "boardB";

static i2c_master_bus_handle_t s_bus[2];
static i2c_master_dev_handle_t s_sht[2], s_grl[2];
static SemaphoreHandle_t s_lock;
static volatile uint16_t s_flags;
static bool s_inited = false;
static adc_oneshot_unit_handle_t s_adc;
static adc_channel_t s_adc_ch[2];
static adc_cali_handle_t s_cali[2];
static bool s_cali_ok[2];
static uint32_t s_att[2], s_fail[2];
static int64_t s_last_recover_note = -1000000;
bool g_boardB_pre_high[2][2] = {{true, true}, {true, true}};   /* [bus][0=SDA,1=SCL] sebelum init */
bool g_boardB_bus2_sda_before = true, g_boardB_bus2_sda_after = true;

#define XFER_MS 80
static const int SDA_PIN[2] = {PIN_I2C1_SDA, PIN_I2C2_SDA};
static const int SCL_PIN[2] = {PIN_I2C1_SCL, PIN_I2C2_SCL};

void board_lock(void) { if (s_lock) xSemaphoreTakeRecursive(s_lock, portMAX_DELAY); }
void board_unlock(void) { if (s_lock) xSemaphoreGiveRecursive(s_lock); }
char board_hw_id(void) { return 'B'; }
int board_th_count(void) { return BOARD_TH_COUNT; }
const char *board_mq_gain(void) { return "att12"; }
const char *board_mq_src(void) { return "adc1"; }
float board_mq_div(void) { return MQ_DIV; }
float board_mq_full_scale_mv(void) { return ADC_FS_MV; }
bool board_vmon_enabled(void) { return false; }
bool board_read_vmon(int32_t *v5d, int32_t *v5a) { return false; }
int board_mark_gpio(void) { return -1; }
void board_note_mq_nopwr(bool nopwr) { (void)nopwr; }   /* v1.0.5 (F7): tidak lagi dipakai menebak adaptor */

/* F7 (v1.0.5): tanpa pemantau tegangan, keberadaan adaptor tidak bisa diketahui. Tebakan dari MQ tanpa tegangan
 * dihapus: kanal MQ kosong atau MQ dingin membuat servo ditolak no_servo_power (node A boot 56). Adaptor dianggap
 * ada, dan hal itu dicatat sekali per boot sebagai event WARN (bukan kode aktif, jadi status tidak WARN terus). */
static portMUX_TYPE s_adapt_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_adapt_noted = false;

static void note_adapter_unknown(const char *why)
{
    portENTER_CRITICAL(&s_adapt_mux);
    bool first = !s_adapt_noted;
    s_adapt_noted = true;
    portEXIT_CRITICAL(&s_adapt_mux);
    if (first) health_note(H_PWR_ADAPTER_UNKNOWN, "%s: adaptor tidak bisa dideteksi, dianggap ada", why);
}

bool board_adapter_present(void)
{
    note_adapter_unknown("varian B tanpa pemantau tegangan");
    return true;
}

uint16_t board_take_cycle_flags(void)
{
    uint16_t f = s_flags;
    s_flags = 0;
    return f;
}

void board_safe_outputs(void)
{
    const int outs[] = {PIN_MQ_EN, PIN_SERVO_EN, PIN_SERVO_PWM, PIN_IR_TX};
    for (size_t i = 0; i < sizeof(outs) / sizeof(outs[0]); i++) {
        gpio_reset_pin(outs[i]);
        gpio_set_direction(outs[i], GPIO_MODE_OUTPUT);
        gpio_set_level(outs[i], 0);
    }
}

bool board_gpio_free(int g)
{
    static const int used[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 43, 44, 48};
    for (size_t i = 0; i < sizeof(used) / sizeof(used[0]); i++) if (used[i] == g) return false;
    return (g >= 14 && g <= 18) || g == 21 || (g >= 38 && g <= 42);
}

bool board_th_configured(int i) { return i >= 0 && i < BOARD_TH_COUNT; }

/* kode grille B: 1 = bus 1, 2 = bus 2 */
static int grille_bus(int n)
{
    if (n >= 0 && n < MAX_AC && n < g_cfg.ac_count && g_cfg.ac[n].grille >= 1) return g_cfg.ac[n].grille - 1;
    return -1;
}

bool board_grille_configured(int n) { return grille_bus(n) >= 0; }

int board_parse_grille(const char *s)
{
    if (!strcmp(s, "none")) return -1;
    if (!strcmp(s, "bus1")) return 1;
    if (!strcmp(s, "bus2")) return 2;
    return -2;
}

void board_th_desc(int i, char *buf, size_t sz) { snprintf(buf, sz, "\"bus\":%d,\"addr\":\"0x%02x\"", i + 1, ADDR_SHT); }
void board_grille_desc(int code, char *buf, size_t sz) { snprintf(buf, sz, "\"bus\":%d,\"addr\":\"0x%02x\"", code, g_cfg.grille_addr); }

static bool lines_high(int b) { return gpio_get_level(SDA_PIN[b]) && gpio_get_level(SCL_PIN[b]); }

static void bus_recover(int b, const char *why)
{
    i2c_master_bus_reset(s_bus[b]);
    s_flags |= RF_I2C_RECOVER;
    if (mono_ms() - s_last_recover_note > 300000) {
        s_last_recover_note = mono_ms();
        health_note(H_I2C_RECOVER, "bus %d: %s", b + 1, why);
    }
    if (!lines_high(b)) {
        if (!health_active(H_I2C_BUS_STUCK)) health_raise(H_I2C_BUS_STUCK, "bus %d (%s)", b + 1, why);
    } else {
        health_clear(H_I2C_BUS_STUCK);
    }
}

/* Pemulihan manual bus 2 sebelum driver dipasang: 9 clock SCL lalu STOP (flowchart rev1 no. 19) */
static void bus2_manual_reset(void)
{
    gpio_reset_pin(PIN_I2C2_SDA);
    gpio_reset_pin(PIN_I2C2_SCL);
    gpio_set_direction(PIN_I2C2_SDA, GPIO_MODE_INPUT_OUTPUT_OD);
    gpio_set_direction(PIN_I2C2_SCL, GPIO_MODE_INPUT_OUTPUT_OD);
    gpio_set_pull_mode(PIN_I2C2_SDA, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_I2C2_SCL, GPIO_PULLUP_ONLY);
    gpio_set_level(PIN_I2C2_SDA, 1);
    gpio_set_level(PIN_I2C2_SCL, 1);
    esp_rom_delay_us(50);
    g_boardB_bus2_sda_before = gpio_get_level(PIN_I2C2_SDA);
    for (int i = 0; i < 9; i++) {
        gpio_set_level(PIN_I2C2_SCL, 0);
        esp_rom_delay_us(30);
        gpio_set_level(PIN_I2C2_SCL, 1);
        esp_rom_delay_us(30);
    }
    gpio_set_level(PIN_I2C2_SDA, 0);       /* STOP: SDA naik saat SCL HIGH */
    esp_rom_delay_us(30);
    gpio_set_level(PIN_I2C2_SDA, 1);
    esp_rom_delay_us(30);
    g_boardB_bus2_sda_after = gpio_get_level(PIN_I2C2_SDA);
    if (!g_boardB_bus2_sda_before && g_boardB_bus2_sda_after)
        health_raise(H_I2C_BUS2_BOOT, "SDA2 LOW setelah boot, normal setelah reset bus");
}

static void read_idle(int b)
{
    gpio_reset_pin(SDA_PIN[b]);
    gpio_reset_pin(SCL_PIN[b]);
    gpio_set_direction(SDA_PIN[b], GPIO_MODE_INPUT);
    gpio_set_direction(SCL_PIN[b], GPIO_MODE_INPUT);
    gpio_set_pull_mode(SDA_PIN[b], GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(SCL_PIN[b], GPIO_PULLUP_ONLY);
    vTaskDelay(pdMS_TO_TICKS(2));
    g_boardB_pre_high[b][0] = gpio_get_level(SDA_PIN[b]);
    g_boardB_pre_high[b][1] = gpio_get_level(SCL_PIN[b]);
}

static void add_dev(int b, uint8_t addr, uint32_t hz, i2c_master_dev_handle_t *h)
{
    i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = hz };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_bus[b], &dc, h));
}

static void adc_init(void)
{
    adc_oneshot_unit_init_cfg_t uc = { .unit_id = ADC_UNIT_1 };
    if (adc_oneshot_new_unit(&uc, &s_adc) != ESP_OK) { ESP_LOGE(TAG, "ADC1 gagal"); return; }
    const int pins[2] = {PIN_MQ0_ADC, PIN_MQ1_ADC};
    bool any_fail = false;
    for (int i = 0; i < 2; i++) {
        adc_unit_t u;
        adc_oneshot_io_to_channel(pins[i], &u, &s_adc_ch[i]);
        adc_oneshot_chan_cfg_t cc = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
        adc_oneshot_config_channel(s_adc, s_adc_ch[i], &cc);
        s_cali_ok[i] = false;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
        adc_cali_curve_fitting_config_t cf = { .unit_id = ADC_UNIT_1, .chan = s_adc_ch[i], .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
        if (adc_cali_create_scheme_curve_fitting(&cf, &s_cali[i]) == ESP_OK) s_cali_ok[i] = true;
#endif
        if (!s_cali_ok[i]) any_fail = true;
    }
    if (any_fail) health_raise(H_ADC_CALI, "skema kalibrasi tidak tersedia, mV memakai perkiraan linier");
}

esp_err_t board_init(void)
{
    if (s_inited) return ESP_OK;
    if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
    read_idle(0);
    bus2_manual_reset();
    read_idle(1);
    for (int b = 0; b < 2; b++) {
        i2c_master_bus_config_t bc = {
            .i2c_port = b,
            .sda_io_num = SDA_PIN[b],
            .scl_io_num = SCL_PIN[b],
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags = { .enable_internal_pullup = true },
        };
        esp_err_t e = i2c_new_master_bus(&bc, &s_bus[b]);
        if (e != ESP_OK) { ESP_LOGE(TAG, "bus %d: %s", b + 1, esp_err_to_name(e)); return e; }
        add_dev(b, ADDR_SHT, g_cfg.i2c_hz, &s_sht[b]);
        add_dev(b, g_cfg.grille_addr, g_cfg.i2c_hz, &s_grl[b]);
    }
    s_inited = true;
    board_lock();
    for (int b = 0; b < 2; b++) {
        if (!lines_high(b)) bus_recover(b, "level LOW saat init");
        sht31_soft_reset(s_sht[b]);               /* bus 2: soft reset sebelum bacaan pertama (rev1 no. 19) */
        uint16_t st = 0;
        if (sht31_read_status(s_sht[b], &st) == SHT_OK && (st & (1u << 13))) {
            sht31_heater_off(s_sht[b]);
            health_raise(H_SHT_HEATER_ON, "t%d heater internal menyala, dimatikan", b);
        }
    }
    for (int n = 0; n < MAX_AC; n++) {
        int b = grille_bus(n);
        if (b >= 0) sht31_soft_reset(s_grl[b]);
    }
    board_unlock();
    adc_init();
    ESP_LOGI(TAG, "I2C %lu Hz di kedua bus, grille alamat 0x%02x", (unsigned long)g_cfg.i2c_hz, g_cfg.grille_addr);
    return ESP_OK;
}

static uint8_t read_sht(int b, i2c_master_dev_handle_t d, int track_idx, float *t, float *rh)
{
    if (!s_inited) return Q_BUS;
    board_lock();
    sht_res_t r = SHT_BUS;
    bool had_crc = false;
    uint16_t raw = 0;
    int attempt;
    for (attempt = 0; attempt < 2; attempt++) {
        r = sht31_measure(d, t, rh, &raw);
        if (r == SHT_OK) break;
        if (r == SHT_CRC) had_crc = true;
    }
    if (attempt == 2) attempt = 1;
    s_att[b]++;
    uint8_t q;
    if (r == SHT_OK) q = sht31_in_range(*t, *rh) ? (attempt ? Q_RETRY : Q_OK) : Q_RANGE;
    else {
        s_fail[b]++;
        q = (r == SHT_CRC) ? Q_CRC : (r == SHT_NACK ? Q_NACK : Q_BUS);
        if (r == SHT_BUS || !lines_high(b)) bus_recover(b, "timeout atau bus error");   /* hanya bus ini */
    }
    if (sht_track(track_idx, q, had_crc, raw)) sht31_soft_reset(d);
    board_unlock();
    return q;
}

uint8_t board_read_th(int i, float *t, float *rh)
{
    if (!board_th_configured(i)) return Q_NOCFG;
    return read_sht(i, s_sht[i], i, t, rh);
}

uint8_t board_read_grille(int n, float *t, float *rh)
{
    int b = grille_bus(n);
    if (b < 0) { if (n >= 0 && n < MAX_GRILLE) sht_track(4 + n, Q_NOCFG, false, 0); return Q_NOCFG; }
    return read_sht(b, s_grl[b], 4 + n, t, rh);
}

uint8_t board_read_mq(int i, float *mv, float *sd)
{
    if (!s_adc || i < 0 || i >= 2) return Q_NOCFG;
    double s = 0, s2 = 0;
    int ok = 0, n = g_cfg.mq_samples;
    for (int k = 0; k < n; k++) {
        int raw = 0, v = 0;
        if (adc_oneshot_read(s_adc, s_adc_ch[i], &raw) != ESP_OK) continue;
        if (s_cali_ok[i]) adc_cali_raw_to_voltage(s_cali[i], raw, &v);
        else v = raw * (int)ADC_FS_MV / 4095;
        s += v;
        s2 += (double)v * v;
        ok++;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    if (!ok) return Q_BUS;
    *mv = (float)(s / ok);
    double var = s2 / ok - (s / ok) * (s / ok);
    *sd = (float)sqrt(var > 0 ? var : 0);
    if (*mv > 0.95f * ADC_FS_MV) return Q_RANGE;
    return ok == n ? Q_OK : Q_RETRY;
}

void board_i2c_hourly(void)
{
    char bad[24] = "";
    for (int b = 0; b < 2; b++) {
        if (s_att[b] >= 10 && s_fail[b] * 100 > s_att[b]) {
            char l[8];
            snprintf(l, sizeof(l), " bus%d", b + 1);
            strncat(bad, l, sizeof(bad) - strlen(bad) - 1);
        }
        s_att[b] = s_fail[b] = 0;
    }
    if (bad[0]) health_raise(H_I2C_ERR_RATE, "gagal > 1%% per jam:%s", bad);
    else health_clear(H_I2C_ERR_RATE);
}

/* dipakai board_selftest.c */
i2c_master_bus_handle_t boardB_bus(int b) { return s_bus[b]; }
i2c_master_dev_handle_t boardB_sht(int b) { return s_sht[b]; }
int boardB_grille_bus(int n) { return grille_bus(n); }
bool boardB_cali_ok(int i) { return s_cali_ok[i]; }
