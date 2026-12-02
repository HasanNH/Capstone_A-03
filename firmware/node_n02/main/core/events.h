/* events.h - EVENTS.LOG di SD, konsol, dan antrean topik MQTT event */
#pragma once
#include "a03.h"

#define EVENTS_FILE SD_BASE "/EVENTS.LOG"

void events_init(void);
/* state: "raised", "cleared", atau NULL untuk kejadian biasa.
 * extra_json: potongan JSON tambahan tanpa kurung, misalnya "\"epoch\":123,\"src\":\"ntp\"", boleh NULL. */
void events_emit(lvl_t lvl, const char *code, const char *state, const char *detail, const char *extra_json);
void events_sd_enable(bool en);      /* false saat SD gagal atau dicabut aman */
bool events_pop(char *out, size_t sz);   /* payload JSON berikutnya untuk topik event */
int  events_pending(void);
void events_mqtt_enable(bool en);    /* tidak berpengaruh sejak v1.0.4: antrean MQTT selalu aktif */
/* Event sebelum panggilan ini ditahan di RAM dan ditulis dengan nomor boot yang benar saat dipanggil.
 * Panggil setelah nodeinfo_boot_id() dan timekeep_init(). */
void events_boot_ready(void);
/* Tunggu sampai semua baris EVENTS.LOG tertulis (sebelum restart). false = waktu habis atau SD tidak aktif */
bool events_flush(int timeout_ms);
