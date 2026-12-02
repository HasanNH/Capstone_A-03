/* sht31.c - acuan: datasheet Sensirion SHT3x-DIS (perintah 0x2400, 0x30A2, 0xF32D, 0x3066) */
#include "sht31.h"
#include "health.h"
#include <stdio.h>
#include <string.h>

static sht_res_t map_err(esp_err_t e)
{
    if (e == ESP_OK) return SHT_OK;
    if (e == ESP_ERR_INVALID_RESPONSE) return SHT_NACK;
    return SHT_BUS;
}

uint8_t sht31_crc8(const uint8_t *data, int len)
{
    uint8_t crc = 0xFF;
    for (int i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
}

bool sht31_in_range(float t, float rh)
{
    return t >= 0.0f && t <= 60.0f && rh >= 1.0f && rh <= 100.0f;
}

sht_res_t sht31_measure(i2c_master_dev_handle_t d, float *t, float *rh, uint16_t *raw_t)
{
    const uint8_t cmd[2] = {0x24, 0x00};          /* single shot, repeatability tinggi, tanpa clock stretching */
    esp_err_t e = i2c_master_transmit(d, cmd, 2, SHT_XFER_MS);
    if (e != ESP_OK) return map_err(e);
    vTaskDelay(pdMS_TO_TICKS(20));                /* datasheet: maks 15 ms untuk repeatability tinggi */
    uint8_t b[6];
    e = i2c_master_receive(d, b, 6, SHT_XFER_MS);
    if (e != ESP_OK) return map_err(e);
    if (sht31_crc8(b, 2) != b[2] || sht31_crc8(b + 3, 2) != b[5]) return SHT_CRC;
    uint16_t rt = ((uint16_t)b[0] << 8) | b[1];
    uint16_t rr = ((uint16_t)b[3] << 8) | b[4];
    *t = -45.0f + 175.0f * (float)rt / 65535.0f;
    *rh = 100.0f * (float)rr / 65535.0f;
    if (raw_t) *raw_t = rt;
    return SHT_OK;
}

sht_res_t sht31_soft_reset(i2c_master_dev_handle_t d)
{
    const uint8_t cmd[2] = {0x30, 0xA2};
    sht_res_t r = map_err(i2c_master_transmit(d, cmd, 2, SHT_XFER_MS));
    vTaskDelay(pdMS_TO_TICKS(3));                 /* datasheet: maks 1,5 ms */
    return r;
}

sht_res_t sht31_read_status(i2c_master_dev_handle_t d, uint16_t *status)
{
    const uint8_t cmd[2] = {0xF3, 0x2D};
    uint8_t b[3];
    esp_err_t e = i2c_master_transmit(d, cmd, 2, SHT_XFER_MS);
    if (e != ESP_OK) return map_err(e);
    vTaskDelay(pdMS_TO_TICKS(1));
    e = i2c_master_receive(d, b, 3, SHT_XFER_MS);
    if (e != ESP_OK) return map_err(e);
    if (sht31_crc8(b, 2) != b[2]) return SHT_CRC;
    *status = ((uint16_t)b[0] << 8) | b[1];
    return SHT_OK;
}

sht_res_t sht31_heater_off(i2c_master_dev_handle_t d)
{
    const uint8_t cmd[2] = {0x30, 0x66};
    return map_err(i2c_master_transmit(d, cmd, 2, SHT_XFER_MS));
}

/* ---------- pemantau kesehatan ---------- */
#define NTRK 8
static uint8_t  s_fail_run[NTRK];
static uint32_t s_crc_hist[NTRK];      /* 20 bacaan terakhir, bit = ada CRC salah */
static uint16_t s_last_raw[NTRK];
static uint8_t  s_same_run[NTRK];
static uint8_t  s_miss_mask, s_crc_mask, s_range_mask, s_stuck_mask;

static void label(int idx, char *out, size_t sz)
{
    if (idx < 4) snprintf(out, sz, "t%d", idx);
    else snprintf(out, sz, "g%d", idx - 3);
}

static void mask_list(uint8_t m, char *out, size_t sz)
{
    out[0] = 0;
    for (int i = 0; i < NTRK; i++) {
        if (m & (1 << i)) {
            char l[6];
            label(i, l, sizeof(l));
            if (out[0]) strncat(out, " ", sz - strlen(out) - 1);
            strncat(out, l, sz - strlen(out) - 1);
        }
    }
}

static void update_code(hcode_t c, uint8_t mask, uint8_t *prev)
{
    if (mask == *prev) return;
    char det[48];
    mask_list(mask, det, sizeof(det));
    if (mask) {
        if (health_active(c)) health_clear(c);    /* munculkan ulang supaya daftar sensor di event terbaru */
        health_raise(c, "%s", det);
    } else {
        health_clear(c);
    }
    *prev = mask;
}

bool sht_track(int idx, uint8_t q, bool had_crc, uint16_t raw_t)
{
    static uint8_t p_miss, p_crc, p_range, p_stuck;
    if (idx < 0 || idx >= NTRK) return false;
    uint8_t bit = (uint8_t)(1 << idx);
    bool need_reset = false;

    if (q == Q_NOCFG) {
        s_miss_mask &= ~bit; s_crc_mask &= ~bit; s_range_mask &= ~bit; s_stuck_mask &= ~bit;
    } else {
        bool fail = (q == Q_NACK || q == Q_CRC || q == Q_BUS);
        if (fail) { if (s_fail_run[idx] < 255) s_fail_run[idx]++; }
        else s_fail_run[idx] = 0;
        if (s_fail_run[idx] >= 3) s_miss_mask |= bit; else if (!fail) s_miss_mask &= ~bit;

        s_crc_hist[idx] = ((s_crc_hist[idx] << 1) | (had_crc ? 1u : 0u)) & 0xFFFFF;
        if (__builtin_popcount(s_crc_hist[idx]) >= 3) s_crc_mask |= bit; else s_crc_mask &= ~bit;

        if (q == Q_RANGE) s_range_mask |= bit; else if (!fail) s_range_mask &= ~bit;

        if (q == Q_OK || q == Q_RETRY) {
            if (raw_t == s_last_raw[idx]) { if (s_same_run[idx] < 255) s_same_run[idx]++; }
            else s_same_run[idx] = 0;
            s_last_raw[idx] = raw_t;
            if (s_same_run[idx] >= 20) {
                s_stuck_mask |= bit;
                if (s_same_run[idx] == 20) need_reset = true;
            } else {
                s_stuck_mask &= ~bit;
            }
        }
    }
    update_code(H_SHT_MISSING, s_miss_mask, &p_miss);
    update_code(H_SHT_CRC, s_crc_mask, &p_crc);
    update_code(H_SHT_RANGE, s_range_mask, &p_range);
    update_code(H_SHT_STUCK, s_stuck_mask, &p_stuck);
    return need_reset;
}
