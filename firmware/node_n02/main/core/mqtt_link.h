/* mqtt_link.h - klien MQTT TLS ke EMQX Serverless, LWT, menunggu PUBACK */
#pragma once
#include "a03.h"
#include "health.h"

typedef void (*mqtt_cmd_cb_t)(const char *topic, int tlen, const char *data, int dlen);

esp_err_t mqtt_link_start(bool subscribe_cmds, TaskHandle_t notify_on_connect);
void      mqtt_link_stop(void);
/* Terbitkan status retained online:false (isi sama dengan LWT), misalnya sebelum klien sengaja dihentikan */
int       mqtt_link_publish_offline(int wait_ms);
bool      mqtt_link_connected(void);
uint32_t  mqtt_link_conn_count(void);
void      mqtt_link_topic(const char *leaf, char *out, size_t sz);
/* 0 = terkirim (dan PUBACK diterima kalau wait_ms > 0), -1 = tidak tersambung/gagal, -2 = PUBACK tidak datang */
int       mqtt_link_publish(const char *leaf, const char *payload, int qos, bool retain, int wait_ms);
/* Taruh pesan di outbox esp-mqtt tanpa menunggu jaringan; aman dari handler event MQTT (v1.0.5).
 * >= 0 = id pesan, -1 = tidak tersambung atau gagal, -2 = outbox penuh */
int       mqtt_link_enqueue(const char *leaf, const char *payload, int qos, bool retain);
void      mqtt_link_set_cmd_cb(mqtt_cmd_cb_t cb);
hcode_t   mqtt_link_last_error(void);      /* H_COUNT kalau tidak ada */
