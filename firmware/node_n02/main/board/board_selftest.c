/* board_selftest.c - cek khusus VARIAN B untuk Langkah 0 (spesifikasi 13.1 no. 4, 5, 6; panduan B uji T1-T4) */
#include "board_api.h"
#include "config.h"
#include "health.h"
#include "selftest.h"
#include "sampler.h"
#include "sht31.h"
#include "driver/i2c_master.h"
#include <stdio.h>
#include <string.h>

extern bool g_boardB_pre_high[2][2];
extern bool g_boardB_bus2_sda_before, g_boardB_bus2_sda_after;
i2c_master_bus_handle_t boardB_bus(int b);
i2c_master_dev_handle_t boardB_sht(int b);
int boardB_grille_bus(int n);
bool boardB_cali_ok(int i);

void board_selftest_i2c(void)
{
    const cfg_t *c = &g_cfg;
    bool stuck = false;
    for (int b = 0; b < 2; b++) {
        if (!g_boardB_pre_high[b][0] || !g_boardB_pre_high[b][1]) stuck = true;
    }
    st_note("bus 2 sebelum reset manual: SDA2=%d, sesudah: SDA2=%d (bahan uji T1/T2)", g_boardB_bus2_sda_before, g_boardB_bus2_sda_after);
    if (stuck) {
        health_raise(H_I2C_BUS_STUCK, "sebelum init bus1 SDA=%d SCL=%d bus2 SDA=%d SCL=%d", g_boardB_pre_high[0][0],
                     g_boardB_pre_high[0][1], g_boardB_pre_high[1][0], g_boardB_pre_high[1][1]);
        st_line("I2C", ST_FAIL, "level idle sebelum init tidak HIGH (bus1 %d/%d, bus2 %d/%d)", g_boardB_pre_high[0][0],
                g_boardB_pre_high[0][1], g_boardB_pre_high[1][0], g_boardB_pre_high[1][1]);
        return;
    }
    bool unknown = false;
    char found[2][64] = {"", ""};
    board_lock();
    for (int b = 0; b < 2; b++) {
        for (uint8_t a = 0x08; a < 0x78; a++) {
            if (i2c_master_probe(boardB_bus(b), a, 20) != ESP_OK) continue;
            char t[8];
            snprintf(t, sizeof(t), " 0x%02x", a);
            strncat(found[b], t, sizeof(found[b]) - strlen(found[b]) - 1);
            bool expected = (a == ADDR_SHT);
            for (int n = 0; n < MAX_AC; n++) if (boardB_grille_bus(n) == b && a == c->grille_addr) expected = true;
            if (!expected) unknown = true;
        }
    }
    board_unlock();
    if (unknown) health_raise(H_I2C_UNKNOWN_DEV, "bus1:%s bus2:%s", found[0], found[1]);
    st_line("I2C", unknown ? ST_WARN : ST_PASS, "dua bus, %lu Hz. Scan (probe 100 kHz) bus1:%s, bus2:%s", (unsigned long)c->i2c_hz,
            found[0][0] ? found[0] : " kosong", found[1][0] ? found[1] : " kosong");
    if (!found[0][0] || !found[1][0]) st_note("probe memakai 100 kHz tetap: kabel 5 m bisa gagal di scan walau pembacaan %lu Hz berhasil", (unsigned long)c->i2c_hz);

    int ok = 0, total = 0;
    for (int s = 0; s < BOARD_TH_COUNT + MAX_AC; s++) {
        bool room = s < BOARD_TH_COUNT;
        int idx = room ? s : s - BOARD_TH_COUNT;
        int b = room ? idx : boardB_grille_bus(idx);
        if (b < 0) continue;
        total++;
        float t = 0, rh = 0;
        int good = 0;
        uint8_t q = Q_BUS;
        for (int k = 0; k < 3; k++) {
            q = room ? board_read_th(idx, &t, &rh) : board_read_grille(idx, &t, &rh);
            if (q == Q_OK || q == Q_RETRY) good++;
        }
        if (good == 3) ok++;
        st_note("%s%d (bus %d): %d/3 baca OK, q=%u, %.2f C %.1f %%RH%s", room ? "t" : "g", room ? idx : idx + 1, b + 1, good, q, t, rh,
                (room && idx == 1 && good < 3) ? "  <- bus 2 di TX/RX, lihat uji T1-T4" : "");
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
    bool cali = boardB_cali_ok(0) && boardB_cali_ok(1);
    st_line("ADC", cali ? ST_PASS : ST_WARN, "ADC1 GP2/GP3 atenuasi 12 dB, kalibrasi %s", cali ? "curve fitting" : "TIDAK tersedia (E-ADC-CALI)");
    st_line("PWR", ST_SKIP, "varian B tidak punya pemantau tegangan. Adaptor tidak bisa dideteksi (v1.0.5)");
    mq_heater_set(true);
    int64_t t0 = mono_ms();
    bool rose[MAX_MQ] = {false, false};
    float mv[MAX_MQ] = {0}, sd[MAX_MQ] = {0};
    while (mono_ms() - t0 < 60000) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        for (int i = 0; i < MAX_MQ; i++) {
            uint8_t q = board_read_mq(i, &mv[i], &sd[i]);
            if ((q == Q_OK || q == Q_RETRY || q == Q_RANGE) && mv[i] > c->mq_off_mv) rose[i] = true;
        }
        if (rose[0] && rose[1]) break;
    }
    st_res_t r = ST_PASS;
    if (!rose[0] && !rose[1]) {
        /* F7 (v1.0.5): MQ tanpa tegangan tidak lagi ditafsirkan sebagai adaptor lepas (bisa juga kanal kosong) */
        health_raise(H_MQ_NOPWR, "tidak naik dalam 60 s (modul tanpa tegangan atau kanal kosong?)");
        r = ST_WARN;
    } else if (!rose[0] || !rose[1]) {
        health_raise(H_MQ_CH_DEAD, "mq%d", rose[0] ? 1 : 0);
        r = ST_WARN;
    }
    st_line("MQ", r, "mq0 %.0f mV (sd %.1f), mq1 %.0f mV (sd %.1f), N=%d%s", mv[0], sd[0], mv[1], sd[1], c->mq_samples,
            r == ST_WARN ? ". Kalau uji lewat USB tanpa adaptor, ini wajar" : "");
    check_mq_off(rose);
    mq_heater_set(false);
}

void board_diag_boot_info(char *buf, size_t sz)
{
    snprintf(buf, sz, "bus1_pre=%d/%d bus2_pre=%d/%d sda2_sebelum=%d sda2_sesudah=%d", g_boardB_pre_high[0][0],
             g_boardB_pre_high[0][1], g_boardB_pre_high[1][0], g_boardB_pre_high[1][1], g_boardB_bus2_sda_before,
             g_boardB_bus2_sda_after);
}
