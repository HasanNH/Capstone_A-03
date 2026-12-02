/* config.c - parser dan validasi CONFIG.TXT */
#include "config.h"
#include "health.h"
#include "secret.h"
#include "board_api.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

static const char *TAG = "cfg";

cfg_t g_cfg;

static const char *s_run_names[] = {"selftest", "logger", "node", "full", "ircap", "coloc", "grille", "aim", "mqtest", "diag"};

const char *run_name(run_t r)
{
    return (r <= RUN_DIAG) ? s_run_names[r] : "?";
}

void config_defaults(cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->hw[0] = 0;
    str_copy(c->node_id, "N00", sizeof(c->node_id));
    str_copy(c->room_id, "room1", sizeof(c->room_id));
    c->run = RUN_SELFTEST;
    c->interval_s = 30;
    c->sht_mask = (BOARD_TH_COUNT >= 4) ? 0x0F : 0x03;
    c->i2c_hz = BOARD_I2C_HZ_DEFAULT;
    c->grille_hz = 50000;
    c->grille_addr = BOARD_GRILLE_ADDR_DEFAULT;
    c->gx_ch = -1;
    c->ac_count = 0;
    for (int i = 0; i < MAX_AC; i++) { c->ac[i].aim_us = 1500; c->ac[i].grille = -1; }
    c->mq_samples = 32;
    c->mq_off_mv = 50;
    c->mq_warmup_s = 86400;
    c->mqtest_pre_s = 60;
    c->mqtest_off_s = 120;
    c->mqtest_on_s = 600;
    c->diag_hold_s = 60;
    c->diag_load_s = 30;
    str_copy(c->diag_ports, "8883,8084,443", sizeof(c->diag_ports));
    str_copy(c->diag_eap_user, "a03-diag-tidak-ada", sizeof(c->diag_eap_user));
    c->diag_reboots = 20;
    c->diag_auto_restart = true;
    c->vmon = false;             /* pembagi A2/A3 adalah revisi skematik yang belum tentu terpasang */
    c->wifi[0].auth = WAUTH_PSK;
    c->wifi[1].auth = WAUTH_PSK;
    c->wifi_min_rssi = -80;
    c->eap_method = EAP_TTLS;
    c->eap_phase2 = PH2_PAP;
    c->eap_ca = EAPCA_SD;
    str_copy(c->ntp1, "pool.ntp.org", sizeof(c->ntp1));
    str_copy(c->ntp2, "time.google.com", sizeof(c->ntp2));
    c->mqtt_ca = MQCA_BUNDLE;
    str_copy(c->topic_prefix, "bems", sizeof(c->topic_prefix));
    c->status_s = 300;
    c->replay_rate = 5;
    c->servo = false;
    c->servo_min_us = 1000;
    c->servo_max_us = 2000;
    c->servo_settle_ms = 600;
    c->cmd_min_gap_s = 60;
    c->cmd_ttl_s = 30;
    c->verify_delta_c = 3.0f;
    c->verify_window_s = 300;
    c->led = LED_WS2812;
    c->ir_loopback = true;
    c->ir_merge_ms = 150;        /* = IR_MERGE_MS_DEF di irraw.h */
    c->mark = false;
    c->mark_gpio = 2;
}

static void cfg_err(cfg_t *c, const char *key, const char *why)
{
    c->n_errors++;
    if (c->n_errors == 1) snprintf(c->first_error, sizeof(c->first_error), "%s: %s", key, why);
    ESP_LOGE(TAG, "CONFIG.TXT %s: %s", key, why);
}

static bool p_int(cfg_t *c, const char *k, const char *v, int lo, int hi, int *out)
{
    char *end;
    /* Desimal, atau heksadesimal kalau diawali 0x. Basis 0 tidak dipakai karena "030" akan dibaca oktal (24). */
    bool hex = (v[0] == '0' && (v[1] == 'x' || v[1] == 'X'));
    long x = strtol(v, &end, hex ? 16 : 10);
    if (*v == 0 || *end != 0 || x < lo || x > hi) {
        char why[48];
        snprintf(why, sizeof(why), "harus %d sampai %d", lo, hi);
        cfg_err(c, k, why);
        return false;
    }
    *out = (int)x;
    return true;
}

static bool p_bool(cfg_t *c, const char *k, const char *v, bool *out)
{
    if (!strcmp(v, "1")) { *out = true; return true; }
    if (!strcmp(v, "0")) { *out = false; return true; }
    cfg_err(c, k, "harus 0 atau 1");
    return false;
}

static bool p_text(cfg_t *c, const char *k, const char *v, char *out, size_t sz)
{
    if (strlen(v) >= sz) { cfg_err(c, k, "terlalu panjang"); return false; }
    str_copy(out, v, sz);
    return true;
}

static bool p_choice(cfg_t *c, const char *k, const char *v, const char *const *names, int n, int *out)
{
    for (int i = 0; i < n; i++) if (!strcmp(v, names[i])) { *out = i; return true; }
    cfg_err(c, k, "pilihan tidak dikenal");
    return false;
}

static bool is_ac_id(const char *v)
{
    return strlen(v) == 3 && v[0] == 'A' && v[1] == 'C' && v[2] >= '1' && v[2] <= '6';
}

/* Kunci yang hanya berlaku untuk varian A. Di varian B diabaikan tanpa error. */
static bool key_a_only(const char *k)
{
    static const char *a_only[] = {"sht_mask", "grille_hz", "gx_ch", "gx_ac", "vmon", "mark", "mark_gpio"};
    for (size_t i = 0; i < sizeof(a_only) / sizeof(a_only[0]); i++) if (!strcmp(k, a_only[i])) return true;
    return false;
}

static void parse_line(cfg_t *c, char *k, char *v)
{
    bool is_a = (BOARD_HW_CHAR == 'A');
    int x;
    if (key_a_only(k) && !is_a) return;

    if (!strcmp(k, "hw")) {
        if (strcmp(v, "A") && strcmp(v, "B")) { cfg_err(c, k, "harus A atau B"); return; }
        str_copy(c->hw, v, sizeof(c->hw));
    } else if (!strcmp(k, "node_id")) {
        if (!str_is_ident(v, 1, 15)) { cfg_err(c, k, "1 sampai 15 karakter [A-Za-z0-9_-]"); return; }
        str_copy(c->node_id, v, sizeof(c->node_id));
    } else if (!strcmp(k, "room_id")) {
        if (!str_is_ident(v, 1, 15)) { cfg_err(c, k, "1 sampai 15 karakter [A-Za-z0-9_-]"); return; }
        str_copy(c->room_id, v, sizeof(c->room_id));
    } else if (!strcmp(k, "run")) {
        if (p_choice(c, k, v, s_run_names, 10, &x)) c->run = (run_t)x;
    } else if (!strcmp(k, "interval_s")) {
        p_int(c, k, v, 10, 600, &c->interval_s);
    } else if (!strncmp(k, "loc_t", 5) && isdigit((unsigned char)k[5]) && k[6] == 0) {
        int i = k[5] - '0';
        if (i >= BOARD_TH_COUNT) return;     /* kanal yang tidak ada di varian ini: abaikan */
        p_text(c, k, v, c->loc_t[i], sizeof(c->loc_t[i]));
    } else if (!strncmp(k, "loc_mq", 6) && isdigit((unsigned char)k[6]) && k[7] == 0) {
        int i = k[6] - '0';
        if (i >= MAX_MQ) { cfg_err(c, k, "kunci tidak dikenal"); return; }
        p_text(c, k, v, c->loc_mq[i], sizeof(c->loc_mq[i]));
    } else if (!strcmp(k, "sht_mask")) {
        if (p_int(c, k, v, 0x00, 0x0F, &x)) c->sht_mask = (uint8_t)x;
    } else if (!strcmp(k, "i2c_hz")) {
        if (p_int(c, k, v, 10000, 100000, &x)) c->i2c_hz = (uint32_t)x;
    } else if (!strcmp(k, "grille_hz")) {
        if (p_int(c, k, v, 10000, 100000, &x)) c->grille_hz = (uint32_t)x;
    } else if (!strcmp(k, "grille_addr")) {
        if (p_int(c, k, v, 0x44, 0x45, &x)) c->grille_addr = (uint8_t)x;
    } else if (!strcmp(k, "gx_ch")) {
        if (!strcmp(v, "none")) c->gx_ch = -1;
        else if (p_int(c, k, v, 4, 7, &x)) c->gx_ch = x;
    } else if (!strcmp(k, "gx_ac")) {
        if (v[0] && !is_ac_id(v)) { cfg_err(c, k, "harus AC1 sampai AC6"); return; }
        str_copy(c->gx_ac, v, sizeof(c->gx_ac));
    } else if (!strcmp(k, "ac_count")) {
        p_int(c, k, v, 0, MAX_AC, &c->ac_count);
    } else if (!strncmp(k, "ac", 2) && k[2] >= '1' && k[2] <= '3' && k[3] == '_') {
        int i = k[2] - '1';
        const char *f = k + 4;
        if (!strcmp(f, "id")) {
            if (!is_ac_id(v)) { cfg_err(c, k, "harus AC1 sampai AC6"); return; }
            str_copy(c->ac[i].id, v, sizeof(c->ac[i].id));
        } else if (!strcmp(f, "lib")) {
            if (!str_is_ident(v, 1, 23)) { cfg_err(c, k, "nama folder 1 sampai 23 karakter"); return; }
            str_copy(c->ac[i].lib, v, sizeof(c->ac[i].lib));
        } else if (!strcmp(f, "aim_us")) {
            if (v[0] == 0) { c->ac[i].aim_set = false; return; }   /* kosong = belum ditetapkan di P4 */
            if (p_int(c, k, v, 500, 2500, &c->ac[i].aim_us)) c->ac[i].aim_set = true;
        } else if (!strcmp(f, "grille")) {
            int g = board_parse_grille(v);
            if (g == -2) { cfg_err(c, k, "nilai tidak berlaku untuk varian ini"); return; }
            c->ac[i].grille = g;
        } else {
            cfg_err(c, k, "kunci tidak dikenal");
        }
    } else if (!strncmp(k, "loc_ac", 6) && k[6] >= '1' && k[6] <= '3' && k[7] == 0) {
        p_text(c, k, v, c->ac[k[6] - '1'].loc, sizeof(c->ac[0].loc));
    } else if (!strcmp(k, "mq_samples")) {
        p_int(c, k, v, 1, 128, &c->mq_samples);
    } else if (!strcmp(k, "mq_off_mv")) {
        p_int(c, k, v, 0, 500, &c->mq_off_mv);
    } else if (!strcmp(k, "mq_warmup_s")) {
        p_int(c, k, v, 0, 172800, &c->mq_warmup_s);
    } else if (!strcmp(k, "mqtest_pre_s")) {
        p_int(c, k, v, 0, 3600, &c->mqtest_pre_s);
    } else if (!strcmp(k, "mqtest_off_s")) {
        p_int(c, k, v, 10, 3600, &c->mqtest_off_s);
    } else if (!strcmp(k, "mqtest_on_s")) {
        p_int(c, k, v, 60, 86400, &c->mqtest_on_s);
    } else if (!strcmp(k, "diag_steps")) {
        p_text(c, k, v, c->diag_steps, sizeof(c->diag_steps));
    } else if (!strcmp(k, "diag_hold_s")) {
        p_int(c, k, v, 10, 600, &c->diag_hold_s);
    } else if (!strcmp(k, "diag_load_s")) {
        p_int(c, k, v, 10, 300, &c->diag_load_s);
    } else if (!strcmp(k, "diag_ports")) {
        p_text(c, k, v, c->diag_ports, sizeof(c->diag_ports));
    } else if (!strcmp(k, "diag_eap_user")) {
        if (!str_is_ident(v, 3, 31)) { cfg_err(c, k, "3 sampai 31 karakter [A-Za-z0-9_-]"); return; }
        str_copy(c->diag_eap_user, v, sizeof(c->diag_eap_user));
    } else if (!strcmp(k, "diag_reboots")) {
        p_int(c, k, v, 2, 100, &c->diag_reboots);
    } else if (!strcmp(k, "diag_auto_restart")) {
        p_bool(c, k, v, &c->diag_auto_restart);
    } else if (!strcmp(k, "vmon")) {
        p_bool(c, k, v, &c->vmon);
    } else if ((!strcmp(k, "wifi1_auth") || !strcmp(k, "wifi2_auth"))) {
        static const char *n[] = {"psk", "eap"};
        if (p_choice(c, k, v, n, 2, &x)) c->wifi[k[4] - '1'].auth = (wauth_t)x;
    } else if ((!strcmp(k, "wifi1_ssid") || !strcmp(k, "wifi2_ssid"))) {
        p_text(c, k, v, c->wifi[k[4] - '1'].ssid, sizeof(c->wifi[0].ssid));
    } else if ((!strcmp(k, "wifi1_pass") || !strcmp(k, "wifi2_pass"))) {
        int i = k[4] - '1';
        if (strlen(v) > 0 && strlen(v) < 8) { cfg_err(c, k, "password WPA2 minimal 8 karakter"); return; }
        if (p_text(c, k, v, c->wifi[i].pass, sizeof(c->wifi[i].pass))) c->wifi[i].pass_in_cfg = (v[0] != 0);
    } else if (!strcmp(k, "wifi_min_rssi")) {
        p_int(c, k, v, -95, -50, &c->wifi_min_rssi);
    } else if (!strcmp(k, "eap_method")) {
        static const char *n[] = {"ttls", "peap"};
        p_choice(c, k, v, n, 2, &c->eap_method);
    } else if (!strcmp(k, "eap_phase2")) {
        static const char *n[] = {"pap", "mschapv2"};
        p_choice(c, k, v, n, 2, &c->eap_phase2);
    } else if (!strcmp(k, "eap_anon")) {
        p_text(c, k, v, c->eap_anon, sizeof(c->eap_anon));
    } else if (!strcmp(k, "eap_user")) {
        p_text(c, k, v, c->eap_user, sizeof(c->eap_user));
    } else if (!strcmp(k, "eap_pass")) {
        if (p_text(c, k, v, c->eap_pass, sizeof(c->eap_pass))) c->eap_pass_in_cfg = (v[0] != 0);
    } else if (!strcmp(k, "eap_ca")) {
        static const char *n[] = {"none", "bundle", "sd"};
        p_choice(c, k, v, n, 3, &c->eap_ca);
    } else if (!strcmp(k, "eap_domain")) {
        p_text(c, k, v, c->eap_domain, sizeof(c->eap_domain));
    } else if (!strcmp(k, "ntp_server")) {
        p_text(c, k, v, c->ntp1, sizeof(c->ntp1));
    } else if (!strcmp(k, "ntp_server2")) {
        p_text(c, k, v, c->ntp2, sizeof(c->ntp2));
    } else if (!strcmp(k, "mqtt_uri")) {
        if (v[0] && strncmp(v, "mqtts://", 8)) { cfg_err(c, k, "harus diawali mqtts:// (EMQX hanya TLS)"); return; }
        p_text(c, k, v, c->mqtt_uri, sizeof(c->mqtt_uri));
    } else if (!strcmp(k, "mqtt_user")) {
        p_text(c, k, v, c->mqtt_user, sizeof(c->mqtt_user));
    } else if (!strcmp(k, "mqtt_pass")) {
        if (p_text(c, k, v, c->mqtt_pass, sizeof(c->mqtt_pass))) c->mqtt_pass_in_cfg = (v[0] != 0);
    } else if (!strcmp(k, "mqtt_ca")) {
        static const char *n[] = {"bundle", "sd"};
        p_choice(c, k, v, n, 2, &c->mqtt_ca);
    } else if (!strcmp(k, "topic_prefix")) {
        if (!str_is_ident(v, 1, 23)) { cfg_err(c, k, "1 sampai 23 karakter [A-Za-z0-9_-]"); return; }
        str_copy(c->topic_prefix, v, sizeof(c->topic_prefix));
    } else if (!strcmp(k, "status_s")) {
        p_int(c, k, v, 60, 3600, &c->status_s);
    } else if (!strcmp(k, "replay_rate")) {
        p_int(c, k, v, 1, 50, &c->replay_rate);
    } else if (!strcmp(k, "servo")) {
        p_bool(c, k, v, &c->servo);
    } else if (!strcmp(k, "servo_min_us")) {
        p_int(c, k, v, 500, 2500, &c->servo_min_us);
    } else if (!strcmp(k, "servo_max_us")) {
        p_int(c, k, v, 500, 2500, &c->servo_max_us);
    } else if (!strcmp(k, "servo_settle_ms")) {
        p_int(c, k, v, 100, 3000, &c->servo_settle_ms);
    } else if (!strcmp(k, "cmd_min_gap_s")) {
        p_int(c, k, v, 0, 3600, &c->cmd_min_gap_s);
    } else if (!strcmp(k, "cmd_ttl_s")) {
        p_int(c, k, v, 5, 600, &c->cmd_ttl_s);
    } else if (!strcmp(k, "verify_delta_c")) {
        char *end;
        float f = strtof(v, &end);
        if (*end || f < 0.5f || f > 10.0f) { cfg_err(c, k, "harus 0.5 sampai 10"); return; }
        c->verify_delta_c = f;
    } else if (!strcmp(k, "verify_window_s")) {
        p_int(c, k, v, 60, 1800, &c->verify_window_s);
    } else if (!strcmp(k, "led")) {
        static const char *n[] = {"ws2812", "plain", "off"};
        p_choice(c, k, v, n, 3, &c->led);
    } else if (!strcmp(k, "ir_loopback")) {
        p_bool(c, k, v, &c->ir_loopback);
    } else if (!strcmp(k, "ir_merge_ms")) {
        p_int(c, k, v, 50, 2000, &c->ir_merge_ms);   /* v1.0.5 (F1), hanya dipakai run=ircap */
    } else if (!strcmp(k, "mark")) {
        p_bool(c, k, v, &c->mark);
    } else if (!strcmp(k, "mark_gpio")) {
        if (p_int(c, k, v, 0, 48, &x)) {
            if (!board_gpio_free(x)) { cfg_err(c, k, "GPIO dipakai fungsi lain"); return; }
            c->mark_gpio = x;
        }
    } else {
        cfg_err(c, k, "kunci tidak dikenal");
    }
}

static void post_validate(cfg_t *c)
{
    if (c->servo_min_us >= c->servo_max_us) cfg_err(c, "servo_min_us", "harus lebih kecil dari servo_max_us");
    for (int i = 0; i < c->ac_count; i++) {
        char k[16];
        if (!c->ac[i].id[0]) { snprintf(k, sizeof(k), "ac%d_id", i + 1); cfg_err(c, k, "wajib diisi untuk AC yang dihitung ac_count"); }
        if (!c->ac[i].lib[0]) { snprintf(k, sizeof(k), "ac%d_lib", i + 1); cfg_err(c, k, "wajib diisi untuk AC yang dihitung ac_count"); }
        if (c->ac[i].aim_set && (c->ac[i].aim_us < c->servo_min_us || c->ac[i].aim_us > c->servo_max_us)) {
            snprintf(k, sizeof(k), "ac%d_aim_us", i + 1);
            cfg_err(c, k, "di luar servo_min_us sampai servo_max_us");
        }
        if (c->gx_ch >= 0 && c->ac[i].grille == c->gx_ch) {
            snprintf(k, sizeof(k), "ac%d_grille", i + 1);
            cfg_err(c, k, "sama dengan gx_ch");
        }
        for (int j = 0; j < i; j++) {
            if (c->ac[i].grille >= 0 && c->ac[i].grille == c->ac[j].grille) {
                snprintf(k, sizeof(k), "ac%d_grille", i + 1);
                cfg_err(c, k, "dipakai dua AC");
            }
            if (!strcmp(c->ac[i].id, c->ac[j].id)) {
                snprintf(k, sizeof(k), "ac%d_id", i + 1);
                cfg_err(c, k, "dipakai dua AC");
            }
        }
    }
    if (c->wifi[0].auth == WAUTH_EAP && c->wifi[1].auth == WAUTH_EAP && c->wifi[1].ssid[0]) {
        cfg_err(c, "wifi2_auth", "paling banyak satu profil eap");
    }
    if (c->gx_ch >= 0 && !c->gx_ac[0]) cfg_err(c, "gx_ac", "wajib diisi kalau gx_ch dipakai");
    if (BOARD_HW_CHAR == 'A' && c->mark && !board_gpio_free(c->mark_gpio)) cfg_err(c, "mark_gpio", "GPIO dipakai fungsi lain");
}

/* Hash cfg (B5, v1.0.4): CRC32 dari kunci yang mengubah ARTI data dan meta saja: identitas node,
 * interval, label posisi, kanal sensor, clock I2C, pemetaan AC dan grille, parameter MQ, vmon.
 * Tidak termasuk: run=, Wi-Fi, EAP, NTP, MQTT, status_s, replay_rate, servo, perintah, verifikasi, LED,
 * mark, kunci mqtest dan diag, ir_merge_ms (v1.0.5). Akibatnya ganti mode atau jaringan tidak lagi membuat cfg baru.
 * acN_aim_us hanya ikut kalau ditetapkan (aim_set), supaya "kosong" dan "1500" tidak sama.
 * Baris pertama "hashv=2" membedakan aturan ini dari aturan v1.0.1 sampai v1.0.3. */
static uint32_t compute_hash(const cfg_t *c)
{
    char *b = malloc(1536);
    if (!b) return 0;
    int o = 0;
#define P(...) do { if (o < 1500) o += snprintf(b + o, 1536 - o, __VA_ARGS__); } while (0)
    P("hashv=2\nhw=%s\nnode_id=%s\nroom_id=%s\ninterval_s=%d\n", c->hw, c->node_id, c->room_id, c->interval_s);
    for (int i = 0; i < MAX_TH; i++) P("loc_t%d=%s\n", i, c->loc_t[i]);
    for (int i = 0; i < MAX_MQ; i++) P("loc_mq%d=%s\n", i, c->loc_mq[i]);
    P("sht_mask=%u\ni2c_hz=%lu\ngrille_hz=%lu\ngrille_addr=%u\ngx_ch=%d\ngx_ac=%s\nac_count=%d\n", c->sht_mask,
      (unsigned long)c->i2c_hz, (unsigned long)c->grille_hz, c->grille_addr, c->gx_ch, c->gx_ac, c->ac_count);
    for (int i = 0; i < c->ac_count; i++)
        P("ac%d=%s,%s,%d,%d,%s\n", i + 1, c->ac[i].id, c->ac[i].lib, c->ac[i].aim_set ? c->ac[i].aim_us : -1, c->ac[i].grille,
          c->ac[i].loc);
    P("mq=%d,%d,%d,%d\n", c->mq_samples, c->mq_off_mv, c->mq_warmup_s, c->vmon);
#undef P
    uint32_t h = crc32_ieee(0, b, o);
    free(b);
    return h;
}

/* Posisi servo AC ke-i (B4). Kalau acN_aim_us belum ditetapkan: dibagi rata di rentang servo, sama
 * dengan posisi awal sementara di P4. Dipakai P4, Langkah 0, dan aktuasi. */
int config_ac_aim_us(int i)
{
    const cfg_t *c = &g_cfg;
    if (i < 0 || i >= MAX_AC) return (c->servo_min_us + c->servo_max_us) / 2;
    if (c->ac[i].aim_set) return c->ac[i].aim_us;
    if (c->ac_count > 1) return c->servo_min_us + (c->servo_max_us - c->servo_min_us) * i / (c->ac_count - 1);
    return (c->servo_min_us + c->servo_max_us) / 2;
}

void config_load(bool sd_ok)
{
    cfg_t *c = &g_cfg;
    config_defaults(c);
    FILE *f = sd_ok ? fopen(CONFIG_FILE, "r") : NULL;
    if (!f) {
        c->present = false;
        str_copy(c->hw, (BOARD_HW_CHAR == 'A') ? "A" : "B", sizeof(c->hw));
        health_raise(H_CFG_MISSING, "%s", sd_ok ? "CONFIG.TXT tidak ada" : "SD tidak ter-mount");
        c->hash = compute_hash(c);
        return;
    }
    c->present = true;
    char line[256];
    int lineno = 0;
    int n_ph = 0;              /* nilai contoh "ISI-..." dari sd_template yang belum diganti */
    char ph_first[24] = "";
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        if (lineno == 1 && (uint8_t)line[0] == 0xEF && (uint8_t)line[1] == 0xBB && (uint8_t)line[2] == 0xBF)
            memmove(line, line + 3, strlen(line + 3) + 1);   /* BOM UTF-8 dari Notepad */
        str_trim(line);
        if (line[0] == 0 || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) {
            char k[24];
            snprintf(k, sizeof(k), "baris %d", lineno);
            cfg_err(c, k, "tidak ada tanda =");
            continue;
        }
        *eq = 0;
        char *k = line, *v = eq + 1;
        str_trim(k);
        str_trim(v);
        if (strstr(v, "ISI-") && !(key_a_only(k) && BOARD_HW_CHAR != 'A')) {
            if (!n_ph) str_copy(ph_first, k, sizeof(ph_first));
            n_ph++;
        }
        parse_line(c, k, v);
    }
    fclose(f);
    if (!c->hw[0]) c->hw_missing = true;
    post_validate(c);
    c->hash = compute_hash(c);
    if (c->n_errors) health_raise(H_CFG_PARSE, "%s (total %d)", c->first_error, c->n_errors);
    if (!strcmp(c->node_id, "N00")) health_raise(H_CFG_NODEID_DEFAULT, "node_id masih N00");
    if (n_ph) health_raise(H_CFG_PLACEHOLDER, "%s (total %d kunci masih ISI-...)", ph_first, n_ph);
    if (c->eap_pass_in_cfg) health_raise(H_CFG_SECRET_PLAIN, "eap_pass ada di CONFIG.TXT");
}

void config_apply_secrets(void)
{
    cfg_t *c = &g_cfg;
    for (int i = 0; i < 2; i++) {
        if (!c->wifi[i].pass_in_cfg) {
            char key[12];
            snprintf(key, sizeof(key), "wifi%d_pass", i + 1);
            secret_get(key, c->wifi[i].pass, sizeof(c->wifi[i].pass));
        }
    }
    if (!c->eap_pass_in_cfg) secret_get("eap_pass", c->eap_pass, sizeof(c->eap_pass));
    if (!c->mqtt_pass_in_cfg) secret_get("mqtt_pass", c->mqtt_pass, sizeof(c->mqtt_pass));
}

bool config_wifi_enabled(void) { return g_cfg.wifi[0].ssid[0] != 0; }

int config_eap_profile(void)
{
    for (int i = 0; i < 2; i++)
        if (g_cfg.wifi[i].ssid[0] && g_cfg.wifi[i].auth == WAUTH_EAP) return i;
    return -1;
}

void config_print(void)
{
    const cfg_t *c = &g_cfg;
    printf("CONFIG: hw=%s node=%s room=%s run=%s interval=%ds cfg=%08lx%s\n", c->hw, c->node_id, c->room_id,
           run_name(c->run), c->interval_s, (unsigned long)c->hash, c->present ? "" : " (default)");
    for (int i = 0; i < 2; i++) {
        if (c->wifi[i].ssid[0])
            printf("  wifi%d: %s ssid=%s password=%s\n", i + 1, c->wifi[i].auth == WAUTH_EAP ? "eap" : "psk",
                   c->wifi[i].ssid, (c->wifi[i].auth == WAUTH_EAP ? c->eap_pass[0] : c->wifi[i].pass[0]) ? "(ada)" : "(kosong)");
    }
    if (c->mqtt_uri[0]) printf("  mqtt: %s user=%s password=%s\n", c->mqtt_uri, c->mqtt_user, c->mqtt_pass[0] ? "(ada)" : "(kosong)");
    for (int i = 0; i < c->ac_count; i++)
        printf("  %s: lib=%s aim=%dus%s grille=%d loc=%s\n", c->ac[i].id, c->ac[i].lib, config_ac_aim_us(i), c->ac[i].aim_set ? "" : " (sementara)", c->ac[i].grille, c->ac[i].loc);
}
