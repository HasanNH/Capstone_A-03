/* servo.h - servo SG90 pengarah LED IR (spesifikasi 8.2)
 * Urutan: set pulsa target -> SERVO_EN on -> tunggu settle -> (kirim IR) -> 200 ms -> EN off dan PWM off */
#pragma once
#include "a03.h"

esp_err_t servo_init(void);
esp_err_t servo_aim(int us);     /* nyalakan daya, arahkan, tunggu servo_settle_ms. Dibatasi servo_min/max */
void      servo_release(void);   /* tunggu 200 ms, lalu matikan daya dan PWM */
int       servo_last_us(void);   /* posisi terakhir yang diperintahkan, -1 = belum pernah */
