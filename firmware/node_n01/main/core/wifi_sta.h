/* wifi_sta.h - dua profil Wi-Fi (PSK atau Enterprise), pindah otomatis, cek captive portal (spesifikasi 6.2, 6.3) */
#pragma once
#include "a03.h"
#include "health.h"

#define EAP_CA_FILE  SD_BASE "/CERT/EAP_CA.PEM"

void      wifi_init(void);                 /* driver saja, tanpa manajer (dipakai Langkah 0) */
void      wifi_start(bool time_only);      /* driver + manajer profil. time_only: Wi-Fi hanya untuk jam, kode Wi-Fi maks WARN */
bool      wifi_connected(void);            /* tersambung dan punya IP */
int       wifi_profile(void);              /* 1 atau 2, 0 = tidak tersambung */
int       wifi_rssi(void);
uint32_t  wifi_disc_count(void);
esp_err_t wifi_http_probe(int *status, bool *have_date, int64_t *date_epoch);

/* ---- untuk Langkah 0 ---- */
void      wifi_scan_print(void);           /* maksimal 15 jaringan terkuat */
typedef struct {
    bool  configured;
    bool  visible;
    int   rssi;
    bool  got_ip;
    bool  portal;
    int   reason;
    hcode_t code;                          /* H_COUNT = tidak ada masalah */
    char  msg[80];
} wifi_test_t;
void      wifi_test_profile(int idx, wifi_test_t *res);   /* sambung profil tertentu, tetap tersambung kalau berhasil */
void      wifi_disconnect(void);
