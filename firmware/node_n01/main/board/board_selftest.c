/* board_selftest.c - cek khusus VARIAN A untuk Langkah 0 (spesifikasi 13.1 no. 4, 5, 6) */
#include "board_api.h"
#include "config.h"
#include "health.h"
#include "selftest.h"
#include "sampler.h"
#include "sht31.h"
#include "driver/i2c_master.h"
#include <stdio.h>
#include <string.h>

extern bool g_boardA_pre_sda_high, g_boardA_pre_scl_high;
i2c_master_bus_handle_t boardA_bus(void);
i2c_master_dev_handle_t boardA_sht(void);
i2c_master_dev_handle_t boardA_grl(void);
esp_err_t boardA_mux(int ch);
int boardA_grille_ch(int n);

/* Scan alamat di kanal aktif. Catatan: i2c_master_probe memakai 100 kHz tetap, kabel 5 m bisa gagal di sini
 * walaupun pembacaan normal (yang memakai i2c_hz) berhasil. */
static int scan(uint8_t *found, int max)
{
    int n = 0;
    for (uint8_t a = 0x08; a < 0x78 && n < max; a++) {
        if (i2c_master_probe(boardA_bus(), a, 20) == ESP_OK) found[n++] = a;
    }
    return n;
}

void board_selftest_i2c(void)
{
    const cfg_t *c = &g_cfg;
    if (!g_boardA_pre_sda_high || !g_boardA_pre_scl_high) {
        health_raise(H_I2C_BUS_STUCK, "sebelum init SDA=%d SCL=%d", g_boardA_pre_sda_high, g_boardA_pre_scl_high);
        st_line("I2C", ST_FAIL, "level idle sebelum init: SDA=%d SCL=%d (harus 1)", g_boardA_pre_sda_high, g_boardA_pre_scl_high);
        return;
    }
    board_lock();
    uint8_t f[16];
    bool unknown = false;
    char list[96] = "";
    boardA_mux(-1);
    int n = scan(f, 16);
    bool mux = false, ads = false;
    for (int i = 0; i < n; i++) {
        if (f[i] == ADDR_MUX) mux = true;
        else if (f[i] == ADDR_ADS) ads = true;
        else { unknown = true; char t[8]; snprintf(t, sizeof(t), " 0x%02x", f[i]); strncat(list, t, sizeof(list) - strlen(list) - 1); }
    }
    if (!mux) health_raise(H_I2C_MUX_MISSING, "0x70 tidak menjawab");
    if (!ads) health_raise(H_ADS_MISSING, "0x48 tidak menjawab");
    char chans[160] = "";
    for (int ch = 0; mux && ch < 8; ch++) {
        if (boardA_mux(ch) != ESP_OK) continue;
        uint8_t g[8];
        int m = scan(g, 8);
        uint8_t expect = 0;
        if (board_th_configured(ch)) expect = ADDR_SHT;
        for (int k = 0; k < MAX_GRILLE; k++) if (boardA_grille_ch(k) == ch) expect = c->grille_addr;
        for (int i = 0; i < m; i++) {
            if (g[i] == ADDR_MUX || g[i] == ADDR_ADS) continue;          /* terlihat dari bus utama */
            char t[16];
            snprintf(t, sizeof(t), " ch%d:0x%02x", ch, g[i]);
            strncat(chans, t, sizeof(chans) - strlen(chans) - 1);
            if (g[i] != expect) unknown = true;
        }
    }
    boardA_mux(-1);
    board_unlock();
    if (unknown) health_raise(H_I2C_UNKNOWN_DEV, "alamat tak terduga%s", list);
    st_res_t r = (!mux || !ads) ? ST_FAIL : (unknown ? ST_WARN : ST_PASS);
    st_line("I2C", r, "mux 0x70 %s, ads 0x48 %s, %lu Hz", mux ? "ada" : "TIDAK ADA", ads ? "ada" : "TIDAK ADA", (unsigned long)c->i2c_hz);
    st_note("scan per kanal (probe 100 kHz):%s", chans[0] ? chans : " kosong");
    if (list[0]) st_note("alamat asing di bus utama:%s", list);

    /* SHT31: soft reset, status register, 3 kali baca */
    int ok = 0, total = 0;
    for (int s = 0; s < BOARD_TH_COUNT + MAX_GRILLE; s++) {
        bool room = s < BOARD_TH_COUNT;
        int idx = room ? s : s - BOARD_TH_COUNT;
        int ch = room ? (board_th_configured(idx) ? idx : -1) : boardA_grille_ch(idx);
        if (ch < 0) continue;
        total++;
        i2c_master_dev_handle_t d = room ? boardA_sht() : boardA_grl();
        board_lock();
        boardA_mux(ch);
        sht_res_t rr = sht31_soft_reset(d);
        uint16_t st = 0;
        bool heater = false;
        if (sht31_read_status(d, &st) == SHT_OK && (st & (1u << 13))) { sht31_heater_off(d); heater = true; }
        boardA_mux(-1);
        board_unlock();
        float t = 0, rh = 0;
        int good = 0;
        uint8_t q = Q_BUS;
        for (int k = 0; k < 3; k++) {
            q = room ? board_read_th(idx, &t, &rh) : board_read_grille(idx, &t, &rh);
            if (q == Q_OK || q == Q_RETRY) good++;
        }
        if (heater) health_raise(H_SHT_HEATER_ON, "%s%d", room ? "t" : "g", room ? idx : idx + 1);
        if (good == 3) ok++;
        st_note("%s%d (kanal %d): %s, %d/3 baca OK, q=%u, %.2f C %.1f %%RH%s", room ? "t" : "g", room ? idx : idx + 1, ch,
                rr == SHT_OK ? "menjawab" : "TIDAK menjawab", good, q, t, rh, heater ? ", heater internal dimatikan" : "");
    }
    st_line("SHT", total == 0 ? ST_SKIP : (ok == total ? ST_PASS : ST_FAIL), "%d/%d SHT31 OK (ruangan + grille)", ok, total);
}


/* Cek MQ OFF (A8, v1.0.4): setelah heater dimatikan, setiap kanal yang tadi naik harus turun di bawah
 * mq_off_mv dalam MQOFF_WAIT_S. Kalau tidak, MQ_EN tidak memutus catu modul (handover 8.2), sehingga
 * status heater di data hanya mencerminkan perintah. Batas 10 s adalah ASUMSI (spesifikasi 13.3),
 * tetapkan dari uji run=diag mqoff. */
#define MQOFF_WAIT_S 10
static void check_mq_off(const bool rose[MAX_MQ])
{
    const cfg_t *c = &g_cfg;
    if (!rose[0] && !rose[1]) return;          /* modul tidak pernah bertegangan: tidak bisa dinilai */
    mq_heater_set(false);
    bool low[MAX_MQ] = {!rose[0], !rose[1]};
    float mv[MAX_MQ] = {0}, sd;
    int t = 0;
    for (t = 0; t < MQOFF_WAIT_S && !(low[0] && low[1]); t++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        for (int i = 0; i < MAX_MQ; i++) {
            if (low[i]) continue;
            uint8_t q = board_read_mq(i, &mv[i], &sd);
            if ((q == Q_OK || q == Q_RETRY || q == Q_RANGE) && mv[i] < c->mq_off_mv) low[i] = true;
        }
    }
    if (low[0] && low[1]) {
        health_clear(H_PWR_MQ_STUCK_ON);
        st_line("MQOFF", ST_PASS, "MQ_EN=0: semua kanal turun di bawah %d mV dalam %d s", c->mq_off_mv, t);
    } else {
        health_raise(H_PWR_MQ_STUCK_ON, "mq0 %.0f mV, mq1 %.0f mV setelah %d s MQ_EN=0", low[0] ? 0.0f : mv[0], low[1] ? 0.0f : mv[1], MQOFF_WAIT_S);
        st_line("MQOFF", ST_FAIL, "MQ_EN=0 tapi %s%s%s tetap >= %d mV setelah %d s. Lihat PANDUAN_DIAG bagian 1", low[0] ? "" : "mq0",
                (!low[0] && !low[1]) ? " dan " : "", low[1] ? "" : "mq1", c->mq_off_mv, MQOFF_WAIT_S);
    }
}

void board_selftest_power_mq(void)
{
    const cfg_t *c = &g_cfg;
    int32_t v5d = -1, v5a = -1;
    if (!c->vmon) st_note("vmon=0: pemantau +5VD/+5VA tidak dipakai");
    mq_heater_set(false);
    vTaskDelay(pdMS_TO_TICKS(2000));
    bool vm = board_read_vmon(&v5d, &v5a);
    if (vm && v5d < 300 && v5a < 300) {
        /* B6 (v1.0.4): kedua rel ~0 V bisa berarti adaptor lepas (uji lewat USB) ATAU pembagi belum dipasang.
         * Dibedakan dengan menyalakan heater sebentar: kalau MQ bertegangan padahal A2/A3 tetap ~0 V,
         * pembaginya yang tidak ada (sama dengan logika runtime di board_io.c). Sebelumnya langsung
         * dianggap pembagi tidak ada, sehingga uji lewat USB memberi E-PWR-VMON-ABSENT palsu. */
        mq_heater_set(true);
        vTaskDelay(pdMS_TO_TICKS(5000));
        bool mq_live = false;
        for (int i = 0; i < MAX_MQ; i++) {
            float m, sdv;
            uint8_t q = board_read_mq(i, &m, &sdv);
            if ((q == Q_OK || q == Q_RETRY || q == Q_RANGE) && m > c->mq_off_mv) mq_live = true;
        }
        mq_heater_set(false);
        if (mq_live) {
            health_raise(H_PWR_VMON_ABSENT, "A2/A3 ~0 V padahal MQ bertegangan");
            st_note("A2/A3 ~0 V padahal modul MQ bertegangan: pembagi belum dipasang, atau MQ dicatu dari rel lain"
                    " (cek rework +5VA). Set vmon=0 kalau pembagi memang belum dipasang");
            vm = false;
        } else {
            health_raise(H_PWR_ADAPTER_LOST, "+5VA %ld mV, MQ tanpa tegangan", (long)v5a);
            st_line("PWR", ST_WARN, "adaptor tidak terdeteksi (+5VA %ld mV, MQ tanpa tegangan). Wajar saat uji lewat USB", (long)v5a);
            st_line("MQ", ST_SKIP, "adaptor tidak terpasang");
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    if (vm && v5d > 500) {
        health_raise(H_PWR_5VD_STUCK_ON, "+5VD %ld mV saat MQ_EN=0", (long)v5d);
        st_line("PWR", ST_FAIL, "+5VD %ld mV padahal MQ_EN=0 (Q4/Q5?)", (long)v5d);
        return;
    }
    bool adapter = vm ? (v5a >= 4000) : true;
    if (vm && !adapter) {
        health_raise(H_PWR_ADAPTER_LOST, "+5VA %ld mV", (long)v5a);
        st_line("PWR", ST_WARN, "adaptor tidak terdeteksi (+5VA %ld mV). Wajar saat uji lewat USB", (long)v5a);
        st_line("MQ", ST_SKIP, "adaptor tidak terpasang");
        return;
    }
    mq_heater_set(true);
    int64_t t0 = mono_ms();
    bool rose[MAX_MQ] = {false, false};
    float mv[MAX_MQ] = {0}, sd[MAX_MQ] = {0};
    int32_t vh = -1;
    while (mono_ms() - t0 < 60000) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        for (int i = 0; i < MAX_MQ; i++) {
            uint8_t q = board_read_mq(i, &mv[i], &sd[i]);
            if ((q == Q_OK || q == Q_RETRY || q == Q_RANGE) && mv[i] > c->mq_off_mv) rose[i] = true;
        }
        if (vm && mono_ms() - t0 > 10000) { int32_t a, b; if (board_read_vmon(&a, &b)) vh = a; }
        if (rose[0] && rose[1] && (!vm || vh >= 0)) break;
    }
    st_res_t pr = ST_PASS;
    if (vm) {
        if (vh >= 0 && vh < 4900) { health_raise(H_PWR_VH_LOW, "+5VD %ld mV", (long)vh); pr = ST_WARN; }
        if (vh > 5100) { health_raise(H_PWR_VH_HIGH, "+5VD %ld mV", (long)vh); pr = ST_WARN; }
        st_line("PWR", pr, "MQ_EN=0: +5VD %ld mV, +5VA %ld mV, heater menyala: +5VD %ld mV (target 5000 +- 100)", (long)v5d, (long)v5a, (long)vh);
    } else {
        st_line("PWR", ST_SKIP, "pemantau tegangan tidak dipakai");
    }
    st_res_t mr = ST_PASS;
    if (!rose[0] && !rose[1]) { health_raise(H_MQ_NOPWR, "tidak naik dalam 60 s"); mr = ST_WARN; }
    else if (!rose[0] || !rose[1]) { health_raise(H_MQ_CH_DEAD, "mq%d", rose[0] ? 1 : 0); mr = ST_WARN; }
    st_line("MQ", mr, "mq0 %.0f mV (sd %.1f), mq1 %.0f mV (sd %.1f) setelah heater menyala, N=%d", mv[0], sd[0], mv[1], sd[1], c->mq_samples);
    check_mq_off(rose);
    mq_heater_set(false);
}

void board_diag_boot_info(char *buf, size_t sz)
{
    snprintf(buf, sz, "pre_sda=%d pre_scl=%d", g_boardA_pre_sda_high, g_boardA_pre_scl_high);
}
