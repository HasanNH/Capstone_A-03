/* sht31.h - driver SHT31 (single shot 0x2400, CRC-8 0x31) dan pemantau kesehatan per sensor */
#pragma once
#include "a03.h"
#include "driver/i2c_master.h"

typedef enum { SHT_OK = 0, SHT_NACK, SHT_CRC, SHT_BUS } sht_res_t;

#define SHT_XFER_MS 60

sht_res_t sht31_measure(i2c_master_dev_handle_t d, float *t, float *rh, uint16_t *raw_t);
sht_res_t sht31_soft_reset(i2c_master_dev_handle_t d);
sht_res_t sht31_read_status(i2c_master_dev_handle_t d, uint16_t *status);
sht_res_t sht31_heater_off(i2c_master_dev_handle_t d);
uint8_t   sht31_crc8(const uint8_t *data, int len);
bool      sht31_in_range(float t, float rh);       /* 0..60 C, 1..100 %RH (ASUMSI ruangan) */

/* Indeks pemantau: 0..3 sensor ruangan, 4..7 grille g1..g4.
 * had_crc: ada CRC salah di percobaan mana pun pada siklus ini.
 * Mengembalikan true kalau sensor perlu soft reset (nilai macet 20 kali). */
bool      sht_track(int idx, uint8_t q, bool had_crc, uint16_t raw_t);
