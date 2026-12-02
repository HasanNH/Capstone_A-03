/*
 * board_api.h - antarmuka yang dipanggil core/ dan diisi board/ (spesifikasi bagian 4).
 * File ini identik di A dan B. Peta pin dan konstanta varian ada di board/board.h.
 *
 * board.h wajib mendefinisikan:
 *   BOARD_HW_CHAR ('A'/'B'), BOARD_TH_COUNT, BOARD_GRILLE_OWN_MAX, BOARD_HAS_GRILLE_X,
 *   BOARD_I2C_HZ_DEFAULT, BOARD_GRILLE_ADDR_DEFAULT,
 *   PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_SCK, PIN_SD_CS,
 *   PIN_IR_TX, PIN_IR_RX, PIN_MQ_EN, PIN_SERVO_PWM, PIN_SERVO_EN, PIN_LED, PIN_BOOT
 */
#pragma once
#include "a03.h"
#include "board.h"

esp_err_t   board_init(void);                  /* bus I2C, probe sensor, ADC, sesuai g_cfg */
void        board_safe_outputs(void);          /* semua aktuator OFF, dipanggil paling awal */
char        board_hw_id(void);
int         board_th_count(void);
bool        board_th_configured(int i);
uint8_t     board_read_th(int i, float *t, float *rh);
/* n = 0..2: grille milik ac1..ac3, n = 3: grille tambahan (A). Mengembalikan Q_NOCFG kalau tidak ada. */
uint8_t     board_read_grille(int n, float *t, float *rh);
bool        board_grille_configured(int n);
uint8_t     board_read_mq(int i, float *mv, float *sd);
const char *board_mq_gain(void);               /* "pga4096" / "att12" */
const char *board_mq_src(void);                /* "ads1115" / "adc1" */
float       board_mq_div(void);                /* rasio pembagi keluaran MQ */
float       board_mq_full_scale_mv(void);      /* batas jenuh tegangan pin */
bool        board_vmon_enabled(void);
bool        board_read_vmon(int32_t *v5d_mv, int32_t *v5a_mv);   /* false = tidak tersedia */
/* A dengan vmon=1 dan pembagi terpasang: dari +5VA. Selain itu true (tidak bisa dideteksi, dicatat sekali
 * E-PWR-ADAPTER-UNKNOWN). Sejak v1.0.5 (F7) tidak lagi ditebak dari MQ tanpa tegangan. */
bool        board_adapter_present(void);
void        board_note_mq_nopwr(bool nopwr);   /* sejak v1.0.5 tidak dipakai (dipertahankan supaya API tetap) */
uint16_t    board_take_cycle_flags(void);      /* RF_I2C_RECOVER sejak panggilan terakhir */
void        board_lock(void);                  /* kunci bus I2C (sampler, aktuasi, P2/P3) */
void        board_unlock(void);
int         board_parse_grille(const char *s); /* -1 none, >=0 kode, -2 tidak valid */
void        board_th_desc(int i, char *buf, size_t sz);       /* potongan JSON untuk meta */
void        board_grille_desc(int code, char *buf, size_t sz);
bool        board_gpio_free(int gpio);
int         board_mark_gpio(void);             /* -1 kalau varian tidak punya pin penanda */
void        board_i2c_hourly(void);            /* evaluasi laju gagal per kanal (E-I2C-ERR-RATE) */
/* Langkah 0: cek khusus varian, memanggil st_line() */
void        board_selftest_i2c(void);
void        board_selftest_power_mq(void);
/* run=diag bootloop: keadaan bus I2C yang terlihat saat board_init boot ini (teks pendek, tanpa koma) */
void        board_diag_boot_info(char *buf, size_t sz);
