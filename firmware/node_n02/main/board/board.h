/*
 * board.h - peta pin dan konstanta VARIAN B (skematik B terbaru).
 * 2 SHT31 ruangan: bus 1 (GPIO4/5) dan bus 2 (TX=GPIO43/RX=GPIO44), alamat 0x44.
 * Grille 0x45 menumpang di bus 1 dan bus 2 (maksimal 2). MQ135 lewat ADC1 internal GP2/GP3.
 * PERHATIAN: log ROM ESP32-S3 keluar di GPIO43 (SDA2) saat boot. Bus 2 direset setiap boot (uji T1-T4 panduan B).
 */
#pragma once

#define BOARD_HW_CHAR              'B'
#define BOARD_TH_COUNT             2
#define BOARD_GRILLE_OWN_MAX       2
#define BOARD_HAS_GRILLE_X         0
#define BOARD_I2C_HZ_DEFAULT       20000    /* grille menumpang di bus sensor ruangan, Cb sekitar 560 pF (spesifikasi 8.1) */
#define BOARD_GRILLE_ADDR_DEFAULT  0x45

/* Bus I2C */
#define PIN_I2C1_SDA    4
#define PIN_I2C1_SCL    5
#define PIN_I2C2_SDA    43      /* TX / U0TXD */
#define PIN_I2C2_SCL    44      /* RX / U0RXD */
/* microSD (SPI2) - sesuai skematik B */
#define PIN_SD_MISO  7
#define PIN_SD_MOSI  8
#define PIN_SD_SCK   9
#define PIN_SD_CS   10
/* MQ135 ADC1 */
#define PIN_MQ0_ADC     2
#define PIN_MQ1_ADC     3
/* Aktuator dan lain-lain */
#define PIN_MQ_EN       6
#define PIN_SERVO_PWM   11
#define PIN_SERVO_EN    12
#define PIN_IR_TX       13
#define PIN_IR_RX       1
#define PIN_LED         48
#define PIN_BOOT        0

#define ADDR_SHT        0x44
#define MQ_DIV          0.6f      /* pembagi 22k/33k */
#define ADC_FS_MV       3100.0f   /* perkiraan batas atas terkalibrasi atenuasi 12 dB (ASUMSI, cek di Langkah 0) */
