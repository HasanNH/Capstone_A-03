/* actuate.h - perintah per AC (kontrak bagian 5), arahkan servo, kirim IR, verifikasi grille, ack */
#pragma once
#include "a03.h"

void        actuate_start(void);
const char *actuate_state_str(int ac_idx);     /* unknown / commanded / on / off */
/* Dipakai P4: kirim state tertentu ke AC ke-i (servo diarahkan dulu kalau aktif) */
esp_err_t   actuate_send_state(int ac_idx, const char *state);
