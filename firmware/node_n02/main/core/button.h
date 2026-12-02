/* button.h - tombol BOOT GPIO0 (spesifikasi bagian 5)
 * Tahan 3 s lalu lepas : aman cabut SD
 * Tahan 10 s           : reboot ke Langkah 0 sekali
 * Tekan < 1 s          : callback (dipakai P4 untuk kirim OFF) */
#pragma once
#include "a03.h"

typedef void (*button_cb_t)(void);
void button_start(button_cb_t short_press, button_cb_t safe_remove);
