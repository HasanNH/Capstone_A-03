/* supervisor.h - watchdog per task, status berkala, pemantau runtime */
#pragma once
#include "a03.h"

typedef enum { HB_SAMPLER = 0, HB_STORAGE, HB_NET, HB_ACTUATE, HB_WIFI, HB_COUNT } hb_t;

void   sup_register(hb_t t, int timeout_s);   /* task ikut dipantau; dipanggil dari dalam task itu sendiri */
void   sup_beat(hb_t t);
void   supervisor_start(bool mqtt_mode);
void   supervisor_status_now(void);           /* minta status MQTT segera (kondisi berubah) */
size_t supervisor_status_json(char *buf, size_t sz, bool online);
