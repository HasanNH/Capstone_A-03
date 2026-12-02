/* board_io.c - VARIAN A: satu bus I2C (GPIO4/5) + PCA9548A + ADS1115 */
#include "board_api.h"
#include "config.h"
#include "health.h"
#include "sht31.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static const char *TAG = "boardA";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_mux, s_mux_g, s_sht, s_grl, s_ads;   /* s_mux_g: mux di clock grille_hz (B7) */
static SemaphoreHandle_t s_lock;
static volatile uint16_t s_flags;
static bool s_inited = false;
static int s_ads_fail_run = 0;
static int32_t s_last_v5a = -1;
static volatile bool s_vmon_absent = false;   /* pembagi A2/A3 terdeteksi belum dipasang (berlaku sampai reset) */
static float s_last_mq_mv[MAX_MQ] = {-1.0f, -1.0f};
static uint32_t s_att[9], s_fail[9];      /* statistik per kanal mux 0..7, indeks 8 = ADS */
bool g_boardA_pre_sda_high = true, g_boardA_pre_scl_high = true;   /* level idle sebelum init (Langkah 0) */

#define XFER_MS 60

void board_lock(void) { if (s_lock) xSemaphoreTakeRecursive(s_lock, portMAX_DELAY); }
void board_unlock(void) { if (s_lock) xSemaphoreGiveRecursive(s_lock); }
char board_hw_id(void) { return 'A'; }
int board_th_count(void) { return BOARD_TH_COUNT; }
const char *board_mq_gain(void) { return "pga4096"; }
const char *board_mq_src(void) { return "ads1115"; }
float board_mq_div(void) { return MQ_DIV; }
float board_mq_full_scale_mv(void) { return ADC_PIN_MAX_MV; }
bool board_vmon_enabled(void) { return g_cfg.vmon && !s_vmon_absent; }
int board_mark_gpio(void) { return g_cfg.mark_gpio; }
void board_note_mq_nopwr(bool nopwr) { (void)nopwr; }   /* v1.0.5 (F7): tidak lagi dipakai menebak adaptor */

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
    static const int used[] = {0, 1, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 43, 44, 48};
    for (size_t i = 0; i < sizeof(used) / sizeof(used[0]); i++) if (used[i] == g) return false;
    return (g >= 2 && g <= 18) || g == 21 || (g >= 38 && g <= 42);
}

bool board_th_configured(int i) { return i >= 0 && i < BOARD_TH_COUNT && (g_cfg.sht_mask & (1 << i)); }

static int grille_channel(int n)
{
    if (n >= 0 && n < MAX_AC) return (n < g_cfg.ac_count) ? g_cfg.ac[n].grille : -1;
    if (n == 3) return g_cfg.gx_ch;
    return -1;
}

bool board_grille_configured(int n) { return grille_channel(n) >= 0; }

int board_parse_grille(const char *s)
{
    if (!strcmp(s, "none")) return -1;
    if (s[0] >= '4' && s[0] <= '7' && s[1] == 0) return s[0] - '0';
    return -2;
}

void board_th_desc(int i, char *buf, size_t sz) { snprintf(buf, sz, "\"mux\":%d,\"addr\":\"0x%02x\"", i, ADDR_SHT); }
void board_grille_desc(int code, char *buf, size_t sz) { snprintf(buf, sz, "\"mux\":%d,\"addr\":\"0x%02x\"", code, g_cfg.grille_addr); }

static esp_err_t mux_select_h(i2c_master_dev_handle_t h, int ch)
{
    uint8_t v = (ch >= 0 && ch < 8) ? (uint8_t)(1 << ch) : 0;
    return i2c_master_transmit(h, &v, 1, XFER_MS);
}

static esp_err_t mux_select(int ch) { return mux_select_h(s_mux, ch); }

static bool lines_high(void) { return gpio_get_level(PIN_I2C_SDA) && gpio_get_level(PIN_I2C_SCL); }

static int64_t s_last_recover_note = -1000000;

static void bus_recover(const char *why)
{
    i2c_master_bus_reset(s_bus);
    s_flags |= RF_I2C_RECOVER;
    if (mono_ms() - s_last_recover_note > 300000) {      /* catatan dibatasi supaya EVENTS.LOG tidak banjir */
        s_last_recover_note = mono_ms();
        health_note(H_I2C_RECOVER, "%s", why);
    }
    if (!lines_high()) {
        if (!health_active(H_I2C_BUS_STUCK)) health_raise(H_I2C_BUS_STUCK, "bus utama (%s)", why);
    } else {
        health_clear(H_I2C_BUS_STUCK);
    }
}

static void add_dev(uint8_t addr, uint32_t hz, i2c_master_dev_handle_t *h)
{
    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = hz,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_bus, &dc, h));
}

static void sht_boot_check(i2c_master_dev_handle_t d, int ch, const char *label)
{
    if (mux_select(ch) != ESP_OK) return;
    i2c_master_dev_handle_t mx = (d == s_grl) ? s_mux_g : s_mux;
    sht31_soft_reset(d);
    uint16_t st = 0;
    if (sht31_read_status(d, &st) == SHT_OK && (st & (1u << 13))) {
        sht31_heater_off(d);
        health_raise(H_SHT_HEATER_ON, "%s heater internal menyala, dimatikan", label);
    }
    mux_select_h(mx, -1);
}

esp_err_t board_init(void)
{
    if (s_inited) return ESP_OK;
    if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
    /* Level idle sebelum driver dipasang (pull-up eksternal) */
    gpio_reset_pin(PIN_I2C_SDA);
    gpio_reset_pin(PIN_I2C_SCL);
    gpio_set_direction(PIN_I2C_SDA, GPIO_MODE_INPUT);
    gpio_set_direction(PIN_I2C_SCL, GPIO_MODE_INPUT);
    gpio_set_pull_mode(PIN_I2C_SDA, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_I2C_SCL, GPIO_PULLUP_ONLY);
    vTaskDelay(pdMS_TO_TICKS(2));
    g_boardA_pre_sda_high = gpio_get_level(PIN_I2C_SDA);
    g_boardA_pre_scl_high = gpio_get_level(PIN_I2C_SCL);

    i2c_master_bus_config_t bc = {
        .i2c_port = 0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags = { .enable_internal_pullup = true },
    };
    esp_err_t e = i2c_new_master_bus(&bc, &s_bus);
    if (e != ESP_OK) { ESP_LOGE(TAG, "bus I2C: %s", esp_err_to_name(e)); return e; }
    add_dev(ADDR_MUX, g_cfg.i2c_hz, &s_mux);
    /* Selama kanal grille terpilih, transaksi ke mux (melepas kanal) ikut lewat kabel grille 5 m,
     * jadi harus memakai clock grille_hz juga (B7). Driver tidak menolak dua handle alamat sama. */
    add_dev(ADDR_MUX, g_cfg.grille_hz, &s_mux_g);
    add_dev(ADDR_SHT, g_cfg.i2c_hz, &s_sht);
    add_dev(g_cfg.grille_addr, g_cfg.grille_hz, &s_grl);
    add_dev(ADDR_ADS, g_cfg.i2c_hz, &s_ads);
    s_inited = true;

    board_lock();
    if (!lines_high()) bus_recover("level LOW saat init");
    if (mux_select(-1) != ESP_OK) health_raise(H_I2C_MUX_MISSING, "0x70 tidak menjawab");
    else health_clear(H_I2C_MUX_MISSING);
    uint8_t reg = 0x01, rb[2];
    if (i2c_master_transmit_receive(s_ads, &reg, 1, rb, 2, XFER_MS) != ESP_OK) health_raise(H_ADS_MISSING, "0x48 tidak menjawab");
    else health_clear(H_ADS_MISSING);
    char label[8];
    for (int i = 0; i < BOARD_TH_COUNT; i++) {
        if (!board_th_configured(i)) continue;
        snprintf(label, sizeof(label), "t%d", i);
        sht_boot_check(s_sht, i, label);
    }
    for (int n = 0; n < MAX_GRILLE; n++) {
        int ch = grille_channel(n);
        if (ch < 0) continue;
        snprintf(label, sizeof(label), "g%d", n + 1);
        sht_boot_check(s_grl, ch, label);
    }
    mux_select(-1);
    board_unlock();
    ESP_LOGI(TAG, "I2C %lu Hz, grille %lu Hz alamat 0x%02x", (unsigned long)g_cfg.i2c_hz, (unsigned long)g_cfg.grille_hz, g_cfg.grille_addr);
    return ESP_OK;
}

/* Baca satu SHT31 di kanal mux tertentu, ulang sekali kalau gagal */
static uint8_t read_sht(i2c_master_dev_handle_t d, int ch, int track_idx, float *t, float *rh)
{
    if (!s_inited) return Q_BUS;
    board_lock();
    sht_res_t r = SHT_BUS;
    bool had_crc = false;
    uint16_t raw = 0;
    int attempt, mux_fail = 0;
    i2c_master_dev_handle_t mx = (d == s_grl) ? s_mux_g : s_mux;   /* B7 */
    for (attempt = 0; attempt < 2; attempt++) {
        if (mux_select_h(mx, ch) != ESP_OK) { r = SHT_BUS; mux_fail++; continue; }
        r = sht31_measure(d, t, rh, &raw);
        if (r == SHT_OK) break;
        if (r == SHT_CRC) had_crc = true;
    }
    if (attempt == 2) attempt = 1;
    mux_select_h(mx, -1);
    if (mux_fail == 2) { if (!health_active(H_I2C_MUX_MISSING)) health_raise(H_I2C_MUX_MISSING, "0x70 tidak menjawab"); }
    else health_clear(H_I2C_MUX_MISSING);
    s_att[ch]++;
    uint8_t q;
    if (r == SHT_OK) q = sht31_in_range(*t, *rh) ? (attempt ? Q_RETRY : Q_OK) : Q_RANGE;
    else {
        s_fail[ch]++;
        q = (r == SHT_CRC) ? Q_CRC : (r == SHT_NACK ? Q_NACK : Q_BUS);
        if (r == SHT_BUS || !lines_high()) bus_recover("timeout atau bus error saat baca SHT");
    }
    if (sht_track(track_idx, q, had_crc, raw)) {
        if (mux_select_h(mx, ch) == ESP_OK) sht31_soft_reset(d);
        mux_select_h(mx, -1);
    }
    board_unlock();
    return q;
}

uint8_t board_read_th(int i, float *t, float *rh)
{
    if (!board_th_configured(i)) { sht_track(i, Q_NOCFG, false, 0); return Q_NOCFG; }
    return read_sht(s_sht, i, i, t, rh);
}

uint8_t board_read_grille(int n, float *t, float *rh)
{
    int ch = grille_channel(n);
    if (ch < 0) { if (n >= 0 && n < MAX_GRILLE) sht_track(4 + n, Q_NOCFG, false, 0); return Q_NOCFG; }
    return read_sht(s_grl, ch, 4 + n, t, rh);
}

/* ADS1115 single shot: OS=1, MUX=AINx-GND, PGA +-4,096 V, single, 128 SPS, komparator mati.
 * Konversi 128 SPS nominal 7,8 ms dan bisa lebih lama karena toleransi osilator internal, sedangkan
 * vTaskDelay(n) bisa kembali setelah n-1 tick. Jadi bit OS di register config diperiksa dulu
 * (datasheet: dibaca 1 = tidak sedang konversi) supaya tidak membaca hasil kanal sebelumnya. */
static bool ads_read_mv(int ch, float *mv)
{
    uint16_t cfgw = 0x8000 | (uint16_t)((4 + ch) << 12) | (1 << 9) | (1 << 8) | (4 << 5) | 0x3;
    uint8_t w[3] = {0x01, (uint8_t)(cfgw >> 8), (uint8_t)(cfgw & 0xFF)};
    if (i2c_master_transmit(s_ads, w, 3, XFER_MS) != ESP_OK) return false;
    vTaskDelay(pdMS_TO_TICKS(8));
    uint8_t creg = 0x01, c[2] = {0, 0};
    bool ready = false;
    for (int k = 0; k < 8 && !ready; k++) {
        if (i2c_master_transmit_receive(s_ads, &creg, 1, c, 2, XFER_MS) != ESP_OK) return false;
        if (c[0] & 0x80) ready = true;
        else vTaskDelay(pdMS_TO_TICKS(1));
    }
    if (!ready) return false;
    uint8_t reg = 0x00, b[2];
    if (i2c_master_transmit_receive(s_ads, &reg, 1, b, 2, XFER_MS) != ESP_OK) return false;
    int16_t raw = (int16_t)((b[0] << 8) | b[1]);
    *mv = raw * (ADS_FS_MV / 32768.0f);
    return true;
}

static uint8_t ads_avg(int ch, int n, float *mean, float *sd)
{
    double s = 0, s2 = 0;
    int ok = 0;
    board_lock();
    mux_select(-1);                                 /* ADS dibaca dengan semua kanal mux mati */
    for (int k = 0; k < n; k++) {
        float v;
        if (ads_read_mv(ch, &v)) { s += v; s2 += (double)v * v; ok++; }
    }
    board_unlock();
    s_att[8]++;
    if (ok == 0) {
        s_fail[8]++;
        if (++s_ads_fail_run >= 3) { if (!health_active(H_ADS_MISSING)) health_raise(H_ADS_MISSING, "gagal 3 kali"); bus_recover("ADS gagal"); }
        return Q_BUS;
    }
    s_ads_fail_run = 0;
    health_clear(H_ADS_MISSING);
    *mean = (float)(s / ok);
    double var = s2 / ok - (s / ok) * (s / ok);
    *sd = (float)sqrt(var > 0 ? var : 0);
    return ok == n ? Q_OK : Q_RETRY;
}

uint8_t board_read_mq(int i, float *mv, float *sd)
{
    if (!s_inited || i < 0 || i >= MAX_MQ) return Q_NOCFG;
    uint8_t q = ads_avg(i == 0 ? ADS_CH_MQ0 : ADS_CH_MQ1, g_cfg.mq_samples, mv, sd);
    s_last_mq_mv[i] = (q == Q_OK || q == Q_RETRY) ? *mv : -1.0f;
    if ((q == Q_OK || q == Q_RETRY) && *mv > 0.95f * ADC_PIN_MAX_MV) q = Q_RANGE;
    return q;
}

bool board_read_vmon(int32_t *v5d, int32_t *v5a)
{
    if (!g_cfg.vmon || !s_inited || s_vmon_absent) return false;
    float a, b, sa, sb;
    uint8_t qa = ads_avg(ADS_CH_V5D, 4, &a, &sa);
    uint8_t qb = ads_avg(ADS_CH_V5A, 4, &b, &sb);
    if (!(qa == Q_OK || qa == Q_RETRY) || !(qb == Q_OK || qb == Q_RETRY)) return false;
    int32_t d = (int32_t)(a / VMON_DIV), s = (int32_t)(b / VMON_DIV);
    if (d < 300 && s < 300) {
        /* Kedua rail ~0 V. Modul MQ dicatu dari +5VD, jadi kalau keluaran MQ jelas bertegangan,
         * +5VD pasti ada dan yang hilang adalah pembaginya. Kalau MQ juga ~0 V, ini memang adaptor lepas. */
        if (s_last_mq_mv[0] > g_cfg.mq_off_mv || s_last_mq_mv[1] > g_cfg.mq_off_mv) {
            s_vmon_absent = true;
            s_last_v5a = -1;
            health_raise(H_PWR_VMON_ABSENT, "A2/A3 ~0 V padahal MQ bertegangan: pembagi belum dipasang, vmon diabaikan");
            return false;
        }
    }
    *v5d = d;
    *v5a = s;
    s_last_v5a = s;
    return true;
}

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
    if (g_cfg.vmon && !s_vmon_absent) {
        if (s_last_v5a >= 0) return s_last_v5a >= 4000;
        return true;                                /* belum ada bacaan +5VA pertama */
    }
    note_adapter_unknown(g_cfg.vmon ? "vmon=1 tapi pembagi A2/A3 tidak ada" : "vmon=0");
    return true;
}

void board_i2c_hourly(void)
{
    char bad[48] = "";
    for (int i = 0; i < 9; i++) {
        if (s_att[i] >= 10 && s_fail[i] * 100 > s_att[i]) {
            char l[12];
            if (i < 8) snprintf(l, sizeof(l), " kanal%d", i); else snprintf(l, sizeof(l), " ads");
            strncat(bad, l, sizeof(bad) - strlen(bad) - 1);
        }
        s_att[i] = s_fail[i] = 0;
    }
    if (bad[0]) health_raise(H_I2C_ERR_RATE, "gagal > 1%% per jam:%s", bad);
    else health_clear(H_I2C_ERR_RATE);
}

/* dipakai board_selftest.c */
i2c_master_bus_handle_t boardA_bus(void) { return s_bus; }
i2c_master_dev_handle_t boardA_sht(void) { return s_sht; }
i2c_master_dev_handle_t boardA_grl(void) { return s_grl; }
esp_err_t boardA_mux(int ch) { return mux_select(ch); }
int boardA_grille_ch(int n) { return grille_channel(n); }
