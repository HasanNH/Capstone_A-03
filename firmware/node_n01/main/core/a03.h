/*
 * a03.h - tipe dan konstanta bersama firmware node A-03.
 * File ini IDENTIK di zip varian A dan B. Perbedaan varian hanya di board/.
 * Acuan: SPESIFIKASI_FIRMWARE.md v3, KONTRAK_MQTT_v2.md, KODE_ERROR.md v3.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_err.h"
#include "esp_log.h"

#define A03_FW_VERSION   "1.0.5"
#define A03_SV           2          /* versi skema payload/CSV */
#define SD_BASE          "/sdcard"

#define MAX_TH           4          /* SHT31 ruangan (A: 4, B: 2) */
#define MAX_GRILLE       4          /* g1..g3 milik AC node ini, g4 = grille tambahan (A) */
#define MAX_AC           3
#define MAX_MQ           2

/* Sumber waktu record */
typedef enum { TSRC_NONE = 0, TSRC_KEPT, TSRC_HTTP, TSRC_NTP } tsrc_t;

/* Tingkat kode error */
typedef enum { LVL_INFO = 0, LVL_WARN = 1, LVL_FAIL = 2 } lvl_t;

/* Langkah yang dijalankan (run= di CONFIG.TXT) */
typedef enum {
    RUN_SELFTEST = 0, RUN_LOGGER, RUN_NODE, RUN_FULL,
    RUN_IRCAP, RUN_COLOC, RUN_GRILLE, RUN_AIM, RUN_MQTEST, RUN_DIAG
} run_t;

/* Kode kualitas per sensor (q) - spesifikasi 9.1 */
enum {
    Q_OK = 0, Q_RETRY = 1, Q_NACK = 2, Q_CRC = 3, Q_BUS = 4,
    Q_RANGE = 5, Q_NOCFG = 6, Q_MQ_NOPWR = 7, Q_HEATER_OFF = 8
};

/* Bendera record (rf) - spesifikasi 9.2 */
#define RF_TIME_INVALID  0x01
#define RF_SD_FAIL       0x02
#define RF_SLOT_MISSED   0x04
#define RF_I2C_RECOVER   0x08
#define RF_MQ_NOPWR      0x10
#define RF_TIME_REALIGN  0x20
#define RF_ADAPTER_LOST  0x40
#define RF_VH_OUT        0x80

typedef struct { float t, rh; uint8_t q; } th_val_t;
typedef struct { float mv, sd; uint8_t q; } mq_val_t;

/* Satu record per slot sampling */
typedef struct {
    uint32_t boot;
    uint32_t seq;
    int64_t  up_ms;
    int32_t  lag_ms;
    int64_t  epoch;              /* detik UTC awal slot, berlaku kalau t_src != NONE */
    uint8_t  t_src;
    uint16_t rf;
    uint32_t cfg;
    th_val_t th[MAX_TH];
    th_val_t g[MAX_GRILLE];
    uint32_t heat_s;
    mq_val_t mq[MAX_MQ];
    int32_t  v5d_mv;             /* -1 = tidak ada */
    int32_t  v5a_mv;             /* -1 = tidak ada */
} record_t;

/* ---- util.c ---- */
uint32_t crc32_ieee(uint32_t crc, const void *buf, size_t len);   /* sama dengan zlib.crc32 */
int64_t  mono_ms(void);
int64_t  mono_us(void);
/* Baca/tulis int64 yang dipakai bersama lintas task atau core (v1.0.4). Xtensa LX7 32-bit: akses
 * 64-bit dua langkah dan bisa terbaca setengah jadi tanpa kunci. */
int64_t  rd64(const volatile int64_t *p);
void     wr64(volatile int64_t *p, int64_t v);
void     str_trim(char *s);
void     str_copy(char *dst, const char *src, size_t dst_sz);
bool     str_is_ident(const char *s, size_t min_len, size_t max_len);  /* [A-Za-z0-9_-] */
void     iso8601_utc(int64_t epoch, char *out, size_t out_sz);         /* YYYY-MM-DDTHH:MM:SSZ */
bool     iso8601_parse(const char *s, int64_t *epoch);
bool     http_date_parse(const char *s, int64_t *epoch);               /* RFC 1123 */
int64_t  timegm_utc(int year, int mon, int day, int hh, int mm, int ss);
size_t   json_escape(const char *in, char *out, size_t out_sz);
float    median_f(const float *v, int n);
void     sd_lock(void);
void     sd_unlock(void);
bool     file_exists(const char *path);
void     mkdir_p(const char *path);
const char *tsrc_name(uint8_t t);
