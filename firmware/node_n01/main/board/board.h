/*
 * board.h - peta pin dan konstanta VARIAN A (skematik A, pinout board.h zip lama).
 * 4 SHT31 ruangan lewat PCA9548A (0x70) kanal 0..3, grille di kanal 4..7, MQ135 lewat ADS1115 (0x48).
 */
#pragma once

#define BOARD_HW_CHAR              'A'
#define BOARD_TH_COUNT             4
#define BOARD_GRILLE_OWN_MAX       3
#define BOARD_HAS_GRILLE_X         1       /* grille tambahan di kanal mux 4..7 (gx_ch) */
#define BOARD_I2C_HZ_DEFAULT       50000
#define BOARD_GRILLE_ADDR_DEFAULT  0x44

/* I2C tunggal */
#define PIN_I2C_SDA     4
#define PIN_I2C_SCL     5
/* microSD (SPI2) */
#define PIN_SD_MISO     7
#define PIN_SD_MOSI     8
#define PIN_SD_SCK      9
#define PIN_SD_CS       10
/* Aktuator dan lain-lain */
#define PIN_MQ_EN       6       /* HIGH = heater MQ menyala (Q4/Q5) */
#define PIN_SERVO_PWM   11
#define PIN_SERVO_EN    12
#define PIN_IR_TX       13
#define PIN_IR_RX       1
#define PIN_LED         48
#define PIN_BOOT        0

/* Alamat I2C */
#define ADDR_MUX        0x70
#define ADDR_ADS        0x48
#define ADDR_SHT        0x44

/* Pembagi 22k/33k: tegangan pin = 33/55 x tegangan sumber */
#define MQ_DIV          0.6f
#define VMON_DIV        0.6f
#define ADS_FS_MV       4096.0f   /* PGA +-4,096 V */
#define ADC_PIN_MAX_MV  3300.0f   /* masukan ADS1115 tidak boleh melebihi VDD 3,3 V */
#define ADS_CH_MQ0      0
#define ADS_CH_MQ1      1
#define ADS_CH_V5D      2
#define ADS_CH_V5A      3
