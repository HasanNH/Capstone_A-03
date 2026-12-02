/* wifi_sta.c
 * Aturan pilih (spesifikasi 6.3): pindai, coba profil yang terlihat dengan RSSI >= wifi_min_rssi sesuai urutan,
 * 3 kali per profil, lalu profil berikutnya. Semua gagal: tunggu 10 s, 30 s, 1 mnt, 2 mnt, 5 mnt.
 * Lengket: bertahan di jaringan yang tersambung sampai putus.
 * Profil eap dihentikan 60 menit setelah 3 kali gagal autentikasi berturut-turut (pelindung akun SSO).
 */
#include "wifi_sta.h"
#include "config.h"
#include "events.h"
#include "timekeep.h"
#include "supervisor.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_eap_client.h"
#include "esp_http_client.h"
#include "freertos/event_groups.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdarg.h>

static const char *TAG = "wifi";

#define BIT_GOT_IP   BIT0
#define BIT_DISC     BIT1
#define BIT_ASSOC    BIT2
#define BIT_SCAN     BIT3

static EventGroupHandle_t s_eg;
static esp_netif_t *s_netif;
static bool s_inited = false;
static volatile bool s_connected = false;
static volatile int s_prof = 0, s_prev_prof = 0;
static volatile int s_last_reason = 0;
static volatile uint32_t s_disc = 0;
static volatile bool s_expect_disc = false;
static char *s_eap_ca = NULL;
static int64_t s_eap_pause_until = 0;
static int s_eap_fail_run = 0;
static int64_t s_portal_until[2];
static volatile int64_t s_disc_times[8];   /* ditulis handler event Wi-Fi, dibaca manajer: rd64/wr64 */
static int s_disc_idx = 0;
static uint8_t s_code_prof[H_COUNT];   /* bit0 = profil 1, bit1 = profil 2 */
static bool s_time_only = false;        /* Wi-Fi hanya untuk jam (logger, P2, P3): kode Wi-Fi maks WARN (B2) */

#define RESCAN_MS      600000           /* pindai ulang saat tersambung, untuk status profil lain (B1) */
#define RSSI_N         10               /* rata-rata bergerak 10 sampel x 30 s = 5 menit (B3) */
#define RSSI_WEAK      (-75)            /* ASUMSI, KODE_ERROR E-WIFI-WEAK */
#define RSSI_OK        (-72)
#define WEAK_DWELL_MS  600000           /* E-WIFI-WEAK minimal aktif 10 menit sebelum boleh hilang */

static const hcode_t s_prof_codes[] = {H_WIFI_NOTFOUND, H_WIFI_AUTH, H_WIFI_EAP_FAIL, H_WIFI_EAP_CA, H_WIFI_CONNECT,
                                        H_WIFI_NOIP, H_WIFI_PORTAL};

/* ---------- kode per profil ---------- */
/* FAIL hanya kalau tidak ada profil tersambung dan Wi-Fi memang dibutuhkan untuk mengirim data */
static lvl_t prof_lvl(void) { return (s_connected || s_time_only) ? LVL_WARN : LVL_FAIL; }

static void apply_levels(void)
{
    for (size_t i = 0; i < sizeof(s_prof_codes) / sizeof(s_prof_codes[0]); i++) {
        hcode_t c = s_prof_codes[i];
        if (health_active(c)) health_set_level(c, prof_lvl());
    }
}

static void prof_raise(int idx, hcode_t c, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void prof_raise(int idx, hcode_t c, const char *fmt, ...)
{
    char det[120];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(det, sizeof(det), fmt, ap);
    va_end(ap);
    s_code_prof[c] |= (uint8_t)(1 << idx);
    health_raise_lvl(c, prof_lvl(), "p%d %s", idx + 1, det);
}

static void prof_clear_one(int idx, hcode_t c)
{
    s_code_prof[c] &= (uint8_t)~(1 << idx);
    if (!s_code_prof[c]) health_clear(c);
}

static void prof_clear_all(int idx)
{
    for (size_t i = 0; i < sizeof(s_prof_codes) / sizeof(s_prof_codes[0]); i++) {
        hcode_t c = s_prof_codes[i];
        s_code_prof[c] &= (uint8_t)~(1 << idx);
        if (!s_code_prof[c]) health_clear(c);
    }
}

/* ---------- event ---------- */
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        xEventGroupSetBits(s_eg, BIT_ASSOC);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)data;
        s_last_reason = d->reason;
        bool was = s_connected;
        s_connected = false;
        xEventGroupClearBits(s_eg, BIT_GOT_IP | BIT_ASSOC);
        xEventGroupSetBits(s_eg, BIT_DISC);
        if (was) {
            s_disc++;
            timekeep_network_down();
            if (!s_expect_disc) {
                wr64(&s_disc_times[s_disc_idx], mono_ms());
                s_disc_idx = (s_disc_idx + 1) % 8;
            }
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        xEventGroupSetBits(s_eg, BIT_SCAN);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_eg, BIT_GOT_IP);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        xEventGroupClearBits(s_eg, BIT_GOT_IP);
    }
}

void wifi_init(void)
{
    if (s_inited) return;
    s_eg = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) ESP_ERROR_CHECK(e);
    s_netif = esp_netif_create_default_wifi_sta();
    char host[24];
    snprintf(host, sizeof(host), "a03-%s", g_cfg.node_id);
    esp_netif_set_hostname(s_netif, host);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, on_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_inited = true;
    int eap = config_eap_profile();
    if (eap >= 0 && g_cfg.eap_ca == EAPCA_NONE)
        health_raise(H_WIFI_EAP_NOVERIFY, "p%d eap_ca=none: server RADIUS tidak diverifikasi", eap + 1);
}

bool wifi_connected(void) { return s_connected; }
int wifi_profile(void) { return s_connected ? s_prof : 0; }
uint32_t wifi_disc_count(void) { return s_disc; }

int wifi_rssi(void)
{
    if (!s_connected) return 0;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) return ap.rssi;
    return 0;
}

/* ---------- EAP ---------- */
static void eap_teardown(void)
{
    esp_wifi_sta_enterprise_disable();
    esp_eap_client_clear_identity();
    esp_eap_client_clear_username();
    esp_eap_client_clear_password();
    esp_eap_client_clear_ca_cert();
}

static bool load_eap_ca(void)
{
    if (s_eap_ca) return true;
    sd_lock();
    FILE *f = fopen(EAP_CA_FILE, "r");
    if (!f) { sd_unlock(); return false; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 16384) { fclose(f); sd_unlock(); return false; }
    s_eap_ca = malloc(n + 1);
    if (s_eap_ca) {
        size_t r = fread(s_eap_ca, 1, n, f);
        s_eap_ca[r] = 0;
    }
    fclose(f);
    sd_unlock();
    if (!s_eap_ca || !strstr(s_eap_ca, "-----BEGIN CERTIFICATE-----")) {
        free(s_eap_ca);
        s_eap_ca = NULL;
        return false;
    }
    return true;
}

static esp_err_t eap_setup(int idx)
{
    const cfg_t *c = &g_cfg;
    if (c->eap_ca == EAPCA_SD) {
        if (!load_eap_ca()) { prof_raise(idx, H_WIFI_EAP_CA, "%s tidak ada atau bukan PEM", EAP_CA_FILE); return ESP_FAIL; }
        esp_eap_client_set_ca_cert((const unsigned char *)s_eap_ca, (int)strlen(s_eap_ca) + 1);
    } else if (c->eap_ca == EAPCA_BUNDLE) {
        if (!c->eap_domain[0]) { prof_raise(idx, H_WIFI_EAP_CA, "eap_ca=bundle tanpa eap_domain"); return ESP_FAIL; }
        esp_eap_client_use_default_cert_bundle(true);
    }
    if (c->eap_domain[0] && c->eap_ca != EAPCA_NONE) esp_eap_client_set_domain_name(c->eap_domain);
    const char *ident = c->eap_anon[0] ? c->eap_anon : c->eap_user;
    esp_eap_client_set_identity((const unsigned char *)ident, (int)strlen(ident));
    esp_eap_client_set_username((const unsigned char *)c->eap_user, (int)strlen(c->eap_user));
    esp_eap_client_set_password((const unsigned char *)c->eap_pass, (int)strlen(c->eap_pass));
    if (c->eap_method == EAP_TTLS) {
        esp_eap_client_set_ttls_phase2_method(c->eap_phase2 == PH2_PAP ? ESP_EAP_TTLS_PHASE2_PAP : ESP_EAP_TTLS_PHASE2_MSCHAPV2);
        esp_eap_client_set_eap_methods(ESP_EAP_TYPE_TTLS);
    } else {
        esp_eap_client_set_eap_methods(ESP_EAP_TYPE_PEAP);
    }
    /* Jam belum valid sebelum jaringan tersambung, jadi masa berlaku sertifikat tidak dicek (spesifikasi 6.2) */
    esp_eap_client_set_disable_time_check(true);
    return esp_wifi_sta_enterprise_enable();
}

/* ---------- sambung satu profil ---------- */
enum { RC_OK = 0, RC_AUTH, RC_NOTFOUND, RC_NOIP, RC_EAPCA, RC_OTHER };

static void do_disconnect(void)
{
    s_expect_disc = true;
    xEventGroupClearBits(s_eg, BIT_DISC);
    if (esp_wifi_disconnect() == ESP_OK) xEventGroupWaitBits(s_eg, BIT_DISC, pdTRUE, pdFALSE, pdMS_TO_TICKS(3000));
    s_connected = false;
    s_expect_disc = false;
}

void wifi_disconnect(void) { do_disconnect(); eap_teardown(); }

/* Alasan yang menandakan kredensial ditolak. AUTH_EXPIRE, CONNECTION_FAIL, BEACON_TIMEOUT dan sejenisnya
 * biasanya masalah radio (sinyal lemah, AP sibuk), jadi tidak dihitung sebagai gagal login. Ini penting
 * untuk pelindung akun SSO: hanya gagal login yang boleh menghentikan profil eap 60 menit. */
static bool reason_is_auth(int r)
{
    return r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || r == WIFI_REASON_HANDSHAKE_TIMEOUT ||
           r == WIFI_REASON_802_1X_AUTH_FAILED;
}

static int try_connect(int idx, int *reason)
{
    const wifi_prof_t *p = &g_cfg.wifi[idx];
    do_disconnect();
    eap_teardown();
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    str_copy((char *)wc.sta.ssid, p->ssid, sizeof(wc.sta.ssid));
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    if (p->auth == WAUTH_EAP) {
        wc.sta.threshold.authmode = WIFI_AUTH_WPA2_ENTERPRISE;   /* jangan mau tersambung ke AP terbuka bernama sama */
        if (eap_setup(idx) != ESP_OK) return RC_EAPCA;
    } else {
        str_copy((char *)wc.sta.password, p->pass, sizeof(wc.sta.password));
        wc.sta.threshold.authmode = p->pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    }
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    xEventGroupClearBits(s_eg, BIT_GOT_IP | BIT_DISC | BIT_ASSOC);
    s_last_reason = 0;
    esp_wifi_connect();
    int timeout = (p->auth == WAUTH_EAP) ? 30000 : 20000;
    EventBits_t b = xEventGroupWaitBits(s_eg, BIT_GOT_IP | BIT_DISC, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout));
    *reason = s_last_reason;
    if (b & BIT_GOT_IP) return RC_OK;
    bool assoc = (xEventGroupGetBits(s_eg) & BIT_ASSOC) != 0;
    if (!(b & BIT_DISC) && assoc) {
        /* Tersambung ke AP tapi DHCP tidak memberi IP */
        b = xEventGroupWaitBits(s_eg, BIT_GOT_IP | BIT_DISC, pdFALSE, pdFALSE, pdMS_TO_TICKS(10000));
        if (b & BIT_GOT_IP) return RC_OK;
        do_disconnect();
        return RC_NOIP;
    }
    do_disconnect();
    int r = s_last_reason;
    *reason = r;
    if (r == WIFI_REASON_NO_AP_FOUND || r == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY) return RC_NOTFOUND;
    if (reason_is_auth(r)) return RC_AUTH;
    return RC_OTHER;
}

/* ---------- pindai ---------- */
typedef struct { bool vis; int rssi; } vis_t;

/* false kalau pemindaian gagal: hasil tidak boleh dibaca sebagai "SSID tidak terlihat" */
static bool scan_profiles(vis_t v[2])
{
    memset(v, 0, sizeof(vis_t) * 2);
    v[0].rssi = v[1].rssi = -127;
    if (esp_wifi_scan_start(NULL, true) != ESP_OK) return false;
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (n > 30) n = 30;
    wifi_ap_record_t *ap = calloc(n ? n : 1, sizeof(wifi_ap_record_t));
    if (!ap) { esp_wifi_clear_ap_list(); return false; }
    esp_wifi_scan_get_ap_records(&n, ap);
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < 2; k++) {
            if (g_cfg.wifi[k].ssid[0] && !strcmp((char *)ap[i].ssid, g_cfg.wifi[k].ssid) && ap[i].rssi > v[k].rssi) {
                v[k].vis = true;
                v[k].rssi = ap[i].rssi;
            }
        }
    }
    free(ap);
    return true;
}

static const char *auth_name(wifi_auth_mode_t a)
{
    switch (a) {
    case WIFI_AUTH_OPEN: return "open";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA-PSK";
    case WIFI_AUTH_WPA2_PSK: return "WPA2-PSK";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2-PSK";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-Enterprise";
    case WIFI_AUTH_WPA3_PSK: return "WPA3-PSK";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3-PSK";
    case WIFI_AUTH_WPA3_ENTERPRISE: return "WPA3-Enterprise";
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE: return "WPA2/WPA3-Enterprise";
    case WIFI_AUTH_WPA3_ENT_192: return "WPA3-Ent-192";
    case WIFI_AUTH_OWE: return "OWE";
    default: return "lain";
    }
}

static int cmp_rssi(const void *a, const void *b)
{
    return ((const wifi_ap_record_t *)b)->rssi - ((const wifi_ap_record_t *)a)->rssi;
}

void wifi_scan_print(void)
{
    if (esp_wifi_scan_start(NULL, true) != ESP_OK) { printf("  pindai gagal\n"); return; }
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (n > 40) n = 40;
    wifi_ap_record_t *ap = calloc(n ? n : 1, sizeof(wifi_ap_record_t));
    if (!ap) return;
    esp_wifi_scan_get_ap_records(&n, ap);
    qsort(ap, n, sizeof(wifi_ap_record_t), cmp_rssi);
    printf("  Jaringan terlihat dari posisi node (%u, maks 15 ditampilkan). \"open\" bisa saja captive portal:\n", n);
    for (int i = 0; i < n && i < 15; i++)
        printf("   %-32s %4d dBm  ch%-2d  %s\n", (char *)ap[i].ssid, ap[i].rssi, ap[i].primary, auth_name(ap[i].authmode));
    free(ap);
}

/* ---------- HTTP: captive portal dan header Date ---------- */
typedef struct { bool have; int64_t date; } probe_ud_t;

static esp_err_t http_evt(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_HEADER && e->header_key && e->header_value && e->user_data) {
        if (!strcasecmp(e->header_key, "Date")) {
            probe_ud_t *u = (probe_ud_t *)e->user_data;
            u->have = http_date_parse(e->header_value, &u->date);
        }
    }
    return ESP_OK;
}

esp_err_t wifi_http_probe(int *status, bool *have_date, int64_t *date_epoch)
{
    probe_ud_t ud = {0};
    esp_http_client_config_t c = {
        .url = "http://connectivitycheck.gstatic.com/generate_204",
        .timeout_ms = 6000,
        .disable_auto_redirect = true,
        .event_handler = http_evt,
        .user_data = &ud,
    };
    *status = 0;
    *have_date = false;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return ESP_FAIL;
    esp_err_t e = esp_http_client_perform(h);
    if (e == ESP_OK) *status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    *have_date = ud.have;
    *date_epoch = ud.date;
    return e;
}

/* ---------- uji satu profil (Langkah 0) ---------- */
void wifi_test_profile(int idx, wifi_test_t *res)
{
    memset(res, 0, sizeof(*res));
    res->code = H_COUNT;
    const wifi_prof_t *p = &g_cfg.wifi[idx];
    if (!p->ssid[0]) return;
    res->configured = true;
    vis_t v[2];
    scan_profiles(v);
    res->visible = v[idx].vis;
    res->rssi = v[idx].rssi;
    if (!res->visible) {
        res->code = H_WIFI_NOTFOUND;
        snprintf(res->msg, sizeof(res->msg), "SSID %s tidak terlihat", p->ssid);
        prof_raise(idx, H_WIFI_NOTFOUND, "%s", res->msg);
        return;
    }
    int reason = 0;
    int rc = try_connect(idx, &reason);
    res->reason = reason;
    if (rc == RC_EAPCA) { res->code = H_WIFI_EAP_CA; snprintf(res->msg, sizeof(res->msg), "CA EAP tidak bisa dipakai"); return; }
    if (rc == RC_NOTFOUND) { res->code = H_WIFI_NOTFOUND; snprintf(res->msg, sizeof(res->msg), "AP tidak ditemukan saat menyambung"); prof_raise(idx, H_WIFI_NOTFOUND, "%s", res->msg); return; }
    if (rc == RC_AUTH) {
        hcode_t c = (p->auth == WAUTH_EAP) ? H_WIFI_EAP_FAIL : H_WIFI_AUTH;
        res->code = c;
        snprintf(res->msg, sizeof(res->msg), "gagal autentikasi (alasan %d)", reason);
        prof_raise(idx, c, "alasan=%d", reason);
        return;
    }
    if (rc == RC_OTHER) {
        res->code = H_WIFI_CONNECT;
        snprintf(res->msg, sizeof(res->msg), "gagal tersambung, bukan karena login (alasan %d)", reason);
        prof_raise(idx, H_WIFI_CONNECT, "alasan=%d", reason);
        return;
    }
    if (rc == RC_NOIP) { res->code = H_WIFI_NOIP; snprintf(res->msg, sizeof(res->msg), "tersambung tapi tidak dapat IP"); prof_raise(idx, H_WIFI_NOIP, "DHCP"); return; }
    res->got_ip = true;
    s_connected = true;
    s_prof = idx + 1;
    int st = 0;
    bool hd = false;
    int64_t dt = 0;
    if (wifi_http_probe(&st, &hd, &dt) == ESP_OK && st != 204) {
        res->portal = true;
        res->code = H_WIFI_PORTAL;
        snprintf(res->msg, sizeof(res->msg), "generate_204 menjawab %d: captive portal", st);
        prof_raise(idx, H_WIFI_PORTAL, "status %d", st);
        return;
    }
    prof_clear_all(idx);
    apply_levels();
    timekeep_network_up();
    snprintf(res->msg, sizeof(res->msg), "IP OK, RSSI %d dBm", wifi_rssi());
}

/* ---------- manajer ---------- */
static void check_flap(void)
{
    int64_t now = mono_ms();
    int n = 0;
    for (int i = 0; i < 8; i++) { int64_t t = rd64(&s_disc_times[i]); if (t && now - t < 3600000) n++; }
    if (n > 5) { if (!health_active(H_WIFI_FLAP)) health_raise(H_WIFI_FLAP, "%d kali putus dalam 1 jam", n); }
    else health_clear(H_WIFI_FLAP);
}

static bool profile_usable(int k, const vis_t *v)
{
    if (!g_cfg.wifi[k].ssid[0] || !v[k].vis) return false;
    if (g_cfg.wifi[k].auth == WAUTH_EAP && mono_ms() < s_eap_pause_until) return false;
    if (mono_ms() < s_portal_until[k]) return false;
    return true;
}

/* E-WIFI-WEAK dengan rata-rata bergerak dan histeresis waktu (B3). Sebelumnya satu sampel tiap 30 s
 * langsung menaikkan dan menghapus kode, sehingga kode berkedip ratusan kali sehari. */
static int s_rssi[RSSI_N], s_rssi_n = 0, s_rssi_i = 0;
static int64_t s_weak_since = 0;

static void rssi_reset(void) { s_rssi_n = 0; s_rssi_i = 0; }

static void rssi_sample(int r)
{
    if (!r) return;
    s_rssi[s_rssi_i] = r;
    s_rssi_i = (s_rssi_i + 1) % RSSI_N;
    if (s_rssi_n < RSSI_N) s_rssi_n++;
    if (s_rssi_n < RSSI_N) return;              /* tunggu 5 menit data pertama */
    int sum = 0;
    for (int i = 0; i < RSSI_N; i++) sum += s_rssi[i];
    int avg = sum / RSSI_N;
    if (avg < RSSI_WEAK) {
        if (!health_active(H_WIFI_WEAK)) {
            health_raise(H_WIFI_WEAK, "RSSI rata-rata 5 menit %d dBm", avg);
            s_weak_since = mono_ms();
        }
    } else if (avg >= RSSI_OK && health_active(H_WIFI_WEAK) && mono_ms() - s_weak_since >= WEAK_DWELL_MS) {
        health_clear(H_WIFI_WEAK);
    }
}

/* Saat tersambung: pindai sesekali supaya status profil lain (misalnya hotspot cadangan) tetap benar (B1) */
static void rescan_others(void)
{
    vis_t v[2];
    if (!scan_profiles(v)) return;
    for (int k = 0; k < 2; k++) {
        if (!g_cfg.wifi[k].ssid[0] || k + 1 == s_prof) continue;
        if (v[k].vis) prof_clear_one(k, H_WIFI_NOTFOUND);
        else prof_raise(k, H_WIFI_NOTFOUND, "SSID %s tidak terlihat", g_cfg.wifi[k].ssid);
    }
}

static void wait_beat(int seconds)
{
    for (int i = 0; i < seconds; i += 10) {
        sup_beat(HB_WIFI);
        vTaskDelay(pdMS_TO_TICKS((seconds - i) > 10 ? 10000 : (seconds - i) * 1000));
    }
}

static void manager_task(void *arg)
{
    static const int backoff_s[] = {10, 30, 60, 120, 300};
    int bo = 0;
    int64_t last_rssi_chk = 0, last_rescan = 0;
    sup_register(HB_WIFI, 300);
    for (;;) {
        sup_beat(HB_WIFI);
        if (s_connected) {
            EventBits_t b = xEventGroupWaitBits(s_eg, BIT_DISC, pdTRUE, pdFALSE, pdMS_TO_TICKS(5000));
            if (b & BIT_DISC) {
                ESP_LOGW(TAG, "putus dari p%d (alasan %d)", s_prof, s_last_reason);
                rssi_reset();
                apply_levels();
                check_flap();
                continue;
            }
            if (mono_ms() - last_rssi_chk > 30000) {
                last_rssi_chk = mono_ms();
                rssi_sample(wifi_rssi());
                check_flap();
                if (health_active(H_WIFI_EAP_PAUSE) && mono_ms() >= s_eap_pause_until) health_clear(H_WIFI_EAP_PAUSE);
            }
            if (mono_ms() - last_rescan > RESCAN_MS) {
                last_rescan = mono_ms();
                rescan_others();
            }
            continue;
        }
        if (health_active(H_WIFI_EAP_PAUSE) && mono_ms() >= s_eap_pause_until) health_clear(H_WIFI_EAP_PAUSE);

        vis_t v[2];
        if (!scan_profiles(v)) { ESP_LOGW(TAG, "pemindaian gagal, coba lagi 10 s"); wait_beat(10); continue; }
        int order[2] = {-1, -1}, no = 0;
        for (int k = 0; k < 2; k++) if (profile_usable(k, v) && v[k].rssi >= g_cfg.wifi_min_rssi) order[no++] = k;
        if (no == 0) {
            /* tidak ada yang memenuhi ambang: coba yang terlihat, mulai dari sinyal terkuat */
            int a = -1, b = -1;
            for (int k = 0; k < 2; k++) if (profile_usable(k, v)) { if (a < 0) a = k; else b = k; }
            if (a >= 0 && b >= 0 && v[b].rssi > v[a].rssi) { int t = a; a = b; b = t; }
            if (a >= 0) order[no++] = a;
            if (b >= 0) order[no++] = b;
        }
        for (int k = 0; k < 2; k++) {
            if (g_cfg.wifi[k].ssid[0] && !v[k].vis) prof_raise(k, H_WIFI_NOTFOUND, "SSID %s tidak terlihat", g_cfg.wifi[k].ssid);
        }
        bool ok = false;
        for (int oi = 0; oi < no && !ok; oi++) {
            int k = order[oi];
            for (int attempt = 0; attempt < 3 && !ok; attempt++) {
                sup_beat(HB_WIFI);
                int reason = 0;
                int rc = try_connect(k, &reason);
                if (rc == RC_OK) {
                    int st = 0;
                    bool hd = false;
                    int64_t dt = 0;
                    s_connected = true;
                    s_prof = k + 1;
                    if (wifi_http_probe(&st, &hd, &dt) == ESP_OK && st != 204) {
                        s_connected = false;
                        prof_raise(k, H_WIFI_PORTAL, "generate_204 menjawab %d", st);
                        s_portal_until[k] = mono_ms() + 600000;
                        do_disconnect();
                        break;
                    }
                    ok = true;
                    if (g_cfg.wifi[k].auth == WAUTH_EAP) s_eap_fail_run = 0;
                    prof_clear_all(k);
                    if (s_prev_prof && s_prev_prof != s_prof)
                        health_note(H_WIFI_SWITCH, "p%d ke p%d", s_prev_prof, s_prof);
                    s_prev_prof = s_prof;
                    apply_levels();
                    ESP_LOGI(TAG, "tersambung ke p%d (%s), RSSI %d", s_prof, g_cfg.wifi[k].ssid, wifi_rssi());
                    timekeep_network_up();
                    rssi_reset();
                    last_rescan = mono_ms();
                    bo = 0;
                } else if (rc == RC_EAPCA) {
                    break;                 /* konfigurasi salah: percobaan ulang tidak menolong */
                } else if (rc == RC_NOTFOUND) {
                    prof_raise(k, H_WIFI_NOTFOUND, "AP tidak ditemukan saat menyambung");
                } else if (rc == RC_NOIP) {
                    prof_raise(k, H_WIFI_NOIP, "tidak dapat IP dari DHCP");
                } else if (rc == RC_OTHER) {
                    prof_raise(k, H_WIFI_CONNECT, "alasan=%d", reason);     /* tidak dihitung sebagai gagal login */
                } else if (g_cfg.wifi[k].auth == WAUTH_EAP) {
                    s_eap_fail_run++;
                    prof_raise(k, H_WIFI_EAP_FAIL, "alasan=%d", reason);
                    if (s_eap_fail_run >= 3) {
                        s_eap_pause_until = mono_ms() + 3600000;
                        s_eap_fail_run = 0;
                        health_raise(H_WIFI_EAP_PAUSE, "p%d dihentikan 60 menit", k + 1);
                        break;
                    }
                } else {
                    prof_raise(k, H_WIFI_AUTH, "alasan=%d", reason);
                }
            }
        }
        if (!ok) {
            apply_levels();
            int w = backoff_s[bo];
            if (bo < 4) bo++;
            ESP_LOGW(TAG, "tidak ada profil tersambung, coba lagi %d s", w);
            wait_beat(w);
        }
    }
}

void wifi_start(bool time_only)
{
    s_time_only = time_only;
    if (!config_wifi_enabled()) {
        health_raise(H_WIFI_NOSSID, "wifi1_ssid kosong");
        return;
    }
    wifi_init();
    xTaskCreate(manager_task, "wifimgr", 6144, NULL, 5, NULL);
}
