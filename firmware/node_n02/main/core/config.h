/* config.h - CONFIG.TXT (spesifikasi bagian 6) */
#pragma once
#include "a03.h"

#define CONFIG_FILE  SD_BASE "/CONFIG.TXT"

typedef enum { WAUTH_PSK = 0, WAUTH_EAP = 1 } wauth_t;
enum { EAP_TTLS = 0, EAP_PEAP = 1 };
enum { PH2_PAP = 0, PH2_MSCHAPV2 = 1 };
enum { EAPCA_NONE = 0, EAPCA_BUNDLE = 1, EAPCA_SD = 2 };
enum { MQCA_BUNDLE = 0, MQCA_SD = 1 };
enum { LED_WS2812 = 0, LED_PLAIN = 1, LED_OFF = 2 };

typedef struct {
    char id[8];          /* AC1..AC6 */
    char lib[24];        /* folder di /IRCMD/ */
    int  aim_us;
    int  grille;         /* kode board: -1 = none */
    char loc[40];
    bool aim_set;        /* acN_aim_us ditulis di config */
} ac_cfg_t;

typedef struct {
    wauth_t auth;
    char ssid[33];
    char pass[65];
    bool pass_in_cfg;
} wifi_prof_t;

typedef struct {
    bool present;                 /* CONFIG.TXT ada */
    bool hw_missing;
    char hw[4];
    char node_id[16];
    char room_id[16];
    run_t run;
    int  interval_s;
    char loc_t[MAX_TH][40];
    char loc_mq[MAX_MQ][40];
    uint8_t  sht_mask;
    uint32_t i2c_hz;
    uint32_t grille_hz;
    uint8_t  grille_addr;
    int  gx_ch;                   /* grille tambahan (A), -1 = none */
    char gx_ac[8];
    int  ac_count;
    ac_cfg_t ac[MAX_AC];
    int  mq_samples;
    int  mq_off_mv;
    int  mq_warmup_s;
    int  mqtest_pre_s;           /* run=mqtest: heater ON sebelum dimatikan */
    int  mqtest_off_s;           /* run=mqtest: lama heater OFF */
    int  mqtest_on_s;            /* run=mqtest: lama heater ON setelah dihidupkan lagi */
    char diag_steps[128];         /* run=diag: daftar langkah, dipisah koma */
    int  diag_hold_s;             /* run=diag: lama menahan kondisi untuk diukur multimeter */
    int  diag_load_s;             /* run=diag brownout: lama beban penuh */
    char diag_ports[48];          /* run=diag ports: port TCP yang dicoba */
    char diag_eap_user[32];       /* run=diag eapreason: username palsu */
    int  diag_reboots;            /* run=diag bootloop: jumlah boot yang dicatat */
    bool diag_auto_restart;       /* run=diag bootloop: restart software otomatis */
    bool vmon;
    wifi_prof_t wifi[2];
    int  wifi_min_rssi;
    int  eap_method;
    int  eap_phase2;
    char eap_anon[64];
    char eap_user[64];
    char eap_pass[64];
    bool eap_pass_in_cfg;
    int  eap_ca;
    char eap_domain[64];
    char ntp1[64];
    char ntp2[64];
    char mqtt_uri[128];
    char mqtt_user[64];
    char mqtt_pass[96];
    bool mqtt_pass_in_cfg;
    int  mqtt_ca;
    char topic_prefix[24];
    int  status_s;
    int  replay_rate;
    bool servo;
    int  servo_min_us;
    int  servo_max_us;
    int  servo_settle_ms;
    int  cmd_min_gap_s;
    int  cmd_ttl_s;
    float verify_delta_c;
    int  verify_window_s;
    int  led;
    bool ir_loopback;
    int  ir_merge_ms;             /* run=ircap: jendela gabung frame IR (v1.0.5, tidak masuk hash) */
    bool mark;
    int  mark_gpio;
    uint32_t hash;                /* CRC32 konfigurasi kanonik tanpa password */
    int  n_errors;
    char first_error[80];
} cfg_t;

extern cfg_t g_cfg;

void        config_defaults(cfg_t *c);
/* Membaca CONFIG.TXT (SD harus sudah di-mount). Mengisi g_cfg dan memunculkan kode CFG. */
void        config_load(bool sd_ok);
/* Mengisi password yang tidak ada di CONFIG.TXT dari NVS (dipanggil setelah secret_import) */
void        config_apply_secrets(void);
const char *run_name(run_t r);
bool        config_wifi_enabled(void);   /* wifi1_ssid diisi */
int         config_eap_profile(void);    /* indeks profil eap, -1 kalau tidak ada */
void        config_print(void);
int         config_ac_aim_us(int i);     /* posisi servo AC ke-i, dibagi rata kalau belum ditetapkan */
