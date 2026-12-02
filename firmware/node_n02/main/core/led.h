/* led.h - pola LED status GPIO48 (KODE_ERROR.md bagian Pola LED) */
#pragma once
#include "a03.h"

void led_init(int type);          /* LED_WS2812 / LED_PLAIN / LED_OFF dari config.h */
void led_start(void);             /* task pola, menyala 2 s dulu sebagai tanda boot */
void led_set_sd_safe(bool on);    /* menyala tetap biru: aman cabut SD */
void led_set_test(bool on);       /* pola uji Langkah 0: merah, hijau, biru bergantian */
void led_set_halt(bool on);       /* hw tidak cocok: kedip area config terus */
void led_flash(uint8_t r, uint8_t g, uint8_t b, int ms);   /* kedip sekali (umpan balik tombol) */
