/* selftest.c - satu kali jalan, semua bagian diperiksa otomatis, ringkasan PASS/WARN/FAIL */
#include "selftest.h"
#include "config.h"
#include "health.h"
#include "events.h"
#include "nodeinfo.h"
#include "timekeep.h"
#include "sdcard.h"
#include "led.h"
#include "wifi_sta.h"
#include "mqtt_link.h"
#include "contract.h"
#include "irraw.h"
#include "servo.h"
#include "sampler.h"
#include "board_api.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

static const char *TAG = "L0";
static char *s_rep;
static size_t s_rep_len;
static int s_fail, s_warn;
static const char *s_res_name[] = {"PASS", "WARN", "FAIL", "SKIP"};

static void rep_add(const char *line)
{
    printf("%s", line);
    if (!s_rep) return;
    size_t n = strlen(line);
    if (s_rep_len + n < 8191) { memcpy(s_rep + s_rep_len, line, n); s_rep_len += n; s_rep[s_rep_len] = 0; }
}

void st_line(const char *area, st_res_t r, const char *fmt, ...)
{
    char msg[200], line[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(line, sizeof(line), "%-7s %-4s  %s\n", area, s_res_name[r], msg);
    rep_add(line);
    if (r == ST_FAIL) s_fail++;
    if (r == ST_WARN) s_warn++;
}

void st_note(const char *fmt, ...)
{
    char msg[200], line[220];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(line, sizeof(line), "              %s\n", msg);
    rep_add(line);
}

static void check_sys(void)
{
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    size_t heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    st_res_t r = ST_PASS;
    if (health_active(H_SYS_RESET_BROWNOUT) || health_active(H_SYS_SAFEMODE)) r = ST_FAIL;
    else if (health_active(H_SYS_RESET_WDT) || health_active(H_SYS_RESET_PANIC) || health_active(H_SYS_BOOTID_RESET)) r = ST_WARN;
    if (heap < 20 * 1024) { health_raise(H_SYS_HEAP_LOW, "%u B", (unsigned)heap); if (r == ST_PASS) r = ST_WARN; }
    st_line("SYS", r, "chip rev %d, %d core, reset=%s, heap=%uKB", ci.revision, ci.cores, nodeinfo_reset_str(), (unsigned)(heap / 1024));
}

static void check_cfg(void)
{
    const cfg_t *c = &g_cfg;
    st_res_t r = ST_PASS;
    if (health_active(H_CFG_PARSE) || health_active(H_CFG_SECRET)) r = ST_FAIL;
    else if (!c->present || health_active(H_CFG_NODEID_DEFAULT) || health_active(H_CFG_SECRET_PLAIN) ||
             health_active(H_CFG_PLACEHOLDER)) r = ST_WARN;
    st_line("CFG", r, "cfg=%08lx node=%s run=%s%s", (unsigned long)c->hash, c->node_id, run_name(c->run),
            c->present ? "" : " (CONFIG.TXT tidak ada, default)");
    if (c->n_errors) st_note("error pertama: %s (total %d)", c->first_error, c->n_errors);
    if (health_active(H_CFG_SECRET_PLAIN)) st_note("eap_pass ada di CONFIG.TXT, pindahkan ke SECRET.TXT");
    if (health_active(H_CFG_PLACEHOLDER)) st_note("masih ada nilai ISI-... dari template: ganti atau kosongkan");
}

static void check_sd(void)
{
    if (!sdcard_ok()) {
        if (!health_active(H_SD_MOUNT)) health_raise(H_SD_MOUNT, "tidak ter-mount");
        st_line("SD", ST_FAIL, "kartu tidak ter-mount");
        return;
    }
    const char *path = SD_BASE "/SYS/STTEST.BIN";
    mkdir_p(SD_BASE "/SYS");
    char *buf = malloc(4096);
    if (!buf) { st_line("SD", ST_WARN, "memori tidak cukup untuk uji"); return; }
    for (int i = 0; i < 4096; i++) buf[i] = (char)(i * 7 + 3);
    bool ok = true;
    int64_t fs_total = 0;
    sd_lock();
    FILE *f = fopen(path, "w");
    if (!f) ok = false;
    for (int i = 0; ok && i < 16; i++) {          /* 64 KB */
        if (fwrite(buf, 1, 4096, f) != 4096) ok = false;
    }
    for (int i = 0; ok && i < 20; i++) {          /* 20 kali fsync, seperti penulisan per record */
        fputs("a03-fsync-test-line-0123456789\n", f);
        fflush(f);
        int64_t t0 = mono_us();
        if (fsync(fileno(f)) != 0) ok = false;
        fs_total += mono_us() - t0;
    }
    if (f) fclose(f);
    if (ok) {
        f = fopen(path, "r");
        char *rb = malloc(4096);
        if (!f || !rb) ok = false;
        for (int i = 0; ok && i < 16; i++) {
            if (fread(rb, 1, 4096, f) != 4096 || memcmp(rb, buf, 4096) != 0) ok = false;
        }
        if (f) fclose(f);
        free(rb);
    }
    remove(path);
    sd_unlock();
    free(buf);
    if (!ok) { health_raise(H_SD_WRITE, "uji tulis-baca gagal"); st_line("SD", ST_FAIL, "uji tulis-baca 64 KB gagal"); return; }
    int avg_ms = (int)(fs_total / 20 / 1000);
    uint64_t tot = 0, fre = 0;
    sdcard_info(&tot, &fre);
    int pct = tot ? (int)(fre * 100 / tot) : 0;
    st_res_t r = ST_PASS;
    if (avg_ms > 200) { health_raise(H_SD_SLOW, "fsync rata-rata %d ms", avg_ms); r = ST_WARN; }
    if (tot && pct < 5) { health_raise(H_SD_LOW_SPACE, "kosong %d%%", pct); r = ST_WARN; }
    st_line("SD", r, "tulis-baca 64 KB OK, fsync rata-rata %d ms, kosong %d%% (%llu MB)", avg_ms, pct,
            (unsigned long long)(fre >> 20));
}

static void check_ir(void)
{
    if (irraw_init() != ESP_OK) { st_line("IR", ST_FAIL, "RMT gagal diinisialisasi"); return; }
    int low = 0;
    for (int i = 0; i < 20; i++) { if (!irraw_rx_idle_high()) low++; vTaskDelay(pdMS_TO_TICKS(10)); }
    if (low >= 18) { health_raise(H_IR_RX_STUCK, "TSOP LOW terus"); st_line("IR", ST_WARN, "keluaran TSOP LOW terus saat diam"); return; }
    if (!g_cfg.ir_loopback) { st_line("IR", ST_PASS, "TSOP diam normal, loopback dimatikan (ir_loopback=0)"); return; }
    int okn = 0;
    for (int i = 0; i < 5; i++) {
        int m = irraw_loopback();
        if (m >= 5) okn++;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (okn == 0) {
        health_raise(H_IR_LOOPBACK, "0/5");
        st_line("IR", ST_WARN, "loopback 0/5 (taruh kertas putih 5-10 cm di depan LED dan TSOP)");
    } else {
        health_clear(H_IR_LOOPBACK);
        st_line("IR", okn >= 4 ? ST_PASS : ST_WARN, "loopback %d/5", okn);
    }
}

static void check_servo(void)
{
    if (!g_cfg.servo) { st_line("SERVO", ST_SKIP, "servo=0"); return; }
    if (!board_adapter_present()) {
        health_raise(H_ACT_SERVO_NOPWR, "adaptor tidak terpasang");
        st_line("SERVO", ST_WARN, "adaptor tidak terpasang, servo tidak diuji");
        return;
    }
    servo_init();
    char list[64] = "";
    bool unset = false;
    for (int i = 0; i < g_cfg.ac_count; i++) if (g_cfg.ac_count > 1 && !g_cfg.ac[i].aim_set) unset = true;
    if (unset) health_raise(H_ACT_AIM_UNSET, "acN_aim_us belum diisi, tetapkan di P4");
    for (int i = 0; i < g_cfg.ac_count; i++) {
        int us = config_ac_aim_us(i);           /* B4: sama dengan P4, bukan 1500 untuk semua AC */
        servo_aim(us);
        vTaskDelay(pdMS_TO_TICKS(700));
        char t[16];
        snprintf(t, sizeof(t), "%s%d", list[0] ? "," : "", us);
        strncat(list, t, sizeof(list) - strlen(list) - 1);
    }
    servo_aim((g_cfg.servo_min_us + g_cfg.servo_max_us) / 2);
    servo_release();
    st_line("SERVO", unset ? ST_WARN : ST_PASS, "bergerak ke posisi %s us lalu kembali. Brownout akan terlihat di boot berikutnya", list[0] ? list : "(belum ada AC)");
}

static bool parse_uri(char *host, size_t hsz, int *port)
{
    const char *u = g_cfg.mqtt_uri;
    if (strncmp(u, "mqtts://", 8)) return false;
    u += 8;
    const char *colon = strchr(u, ':');
    const char *slash = strchr(u, '/');
    size_t n = colon ? (size_t)(colon - u) : (slash ? (size_t)(slash - u) : strlen(u));
    if (n == 0 || n >= hsz) return false;
    memcpy(host, u, n);
    host[n] = 0;
    *port = colon ? atoi(colon + 1) : 8883;
    return true;
}

static void check_mqtt(int prof)
{
    if (!g_cfg.mqtt_uri[0]) { st_line("MQTT", ST_SKIP, "mqtt_uri kosong"); return; }
    char host[96];
    int port = 8883;
    if (!parse_uri(host, sizeof(host), &port)) { st_line("MQTT", ST_FAIL, "mqtt_uri tidak valid"); return; }
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *res = NULL;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
        health_raise(H_MQTT_DNS, "%s", host);
        st_line("MQTT", ST_FAIL, "p%d DNS gagal untuk %s", prof, host);
        return;
    }
    struct sockaddr_in sa = *(struct sockaddr_in *)res->ai_addr;
    freeaddrinfo(res);
    sa.sin_port = htons(port);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    bool tcp_ok = false;
    if (s >= 0) {
        /* connect non-blocking dengan batas 5 s */
        fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
        int c = connect(s, (struct sockaddr *)&sa, sizeof(sa));
        if (c == 0) {
            tcp_ok = true;
        } else if (errno == EINPROGRESS) {
            fd_set wf;
            FD_ZERO(&wf);
            FD_SET(s, &wf);
            struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
            if (select(s + 1, NULL, &wf, NULL, &tv) > 0) {
                int err = 0;
                socklen_t len = sizeof(err);
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
                tcp_ok = (err == 0);
            }
        }
        close(s);
    }
    if (!tcp_ok) {
        health_raise(H_MQTT_TCP, "port %d", port);
        st_line("MQTT", ST_FAIL, "p%d TCP ke %s:%d gagal (firewall, atau deployment EMQX berhenti)", prof, host, port);
        return;
    }
    mqtt_link_start(false, NULL);
    int64_t t0 = mono_ms();
    while (!mqtt_link_connected() && mono_ms() - t0 < 20000) vTaskDelay(pdMS_TO_TICKS(200));
    if (!mqtt_link_connected()) {
        hcode_t c = mqtt_link_last_error();
        mqtt_link_stop();
        st_line("MQTT", ST_FAIL, "p%d DNS dan TCP OK, tapi %s", prof,
                c == H_MQTT_AUTH ? "broker menolak login (E-MQTT-AUTH)" :
                c == H_MQTT_TLS ? "handshake TLS gagal (E-MQTT-TLS)" : "CONNECT tidak berhasil dalam 20 s");
        return;
    }
    char js[200];
    snprintf(js, sizeof(js), "{\"node\":\"%s\",\"boot\":%lu,\"lvl\":\"INFO\",\"code\":\"SELFTEST\",\"state\":null,\"detail\":\"uji PUBACK p%d\"}",
             g_cfg.node_id, (unsigned long)nodeinfo_boot(), prof);
    int64_t p0 = mono_ms();
    int rc = mqtt_link_publish(LEAF_EVENT, js, 1, false, PUBACK_TIMEOUT_MS);
    int ms = (int)(mono_ms() - p0);
    mqtt_link_publish_offline(3000);         /* jangan tinggalkan status retained online:true dari Langkah 0 */
    mqtt_link_stop();
    if (rc != 0) { health_raise(H_MQTT_PUBACK, "uji"); st_line("MQTT", ST_WARN, "p%d tersambung, PUBACK tidak datang dalam 10 s", prof); return; }
    health_clear(H_MQTT_PUBACK);
    st_line("MQTT", ST_PASS, "p%d DNS, TCP %d, TLS, CONNECT OK, PUBACK %d ms", prof, port, ms);
}

static void check_net(void)
{
    if (!config_wifi_enabled()) { health_raise(H_WIFI_NOSSID, "wifi1_ssid kosong"); st_line("NET", ST_SKIP, "wifi1_ssid kosong"); return; }
    wifi_init();
    wifi_scan_print();
    for (int k = 0; k < 2; k++) {
        if (!g_cfg.wifi[k].ssid[0]) continue;
        wifi_test_t t;
        int ntp0 = timekeep_ntp_sync_count();    /* sinkron NTP baru harus terjadi lewat profil ini sendiri */
        wifi_test_profile(k, &t);
        const char *kind = g_cfg.wifi[k].auth == WAUTH_EAP ? "eap" : "psk";
        if (!t.got_ip || t.portal) {
            st_res_t r = (k == 0) ? ST_FAIL : ST_WARN;      /* profil cadangan yang gagal = WARN */
            st_line("WIFI", r, "p%d %s %s: %s", k + 1, kind, g_cfg.wifi[k].ssid, t.msg);
            continue;
        }
        st_line("WIFI", t.rssi < -75 ? ST_WARN : ST_PASS, "p%d %s %s: %s", k + 1, kind, g_cfg.wifi[k].ssid, t.msg);
        if (g_cfg.wifi[k].auth == WAUTH_EAP)
            st_note("EAP %s/%s, verifikasi server: %s", g_cfg.eap_method == EAP_TTLS ? "TTLS" : "PEAP",
                    g_cfg.eap_phase2 == PH2_PAP ? "PAP" : "MSCHAPv2",
                    g_cfg.eap_ca == EAPCA_NONE ? "TIDAK (E-WIFI-EAP-NOVERIFY)" : (g_cfg.eap_ca == EAPCA_SD ? "CA dari SD" : "bundle + domain"));
        int64_t t0 = mono_ms();
        while (timekeep_ntp_sync_count() == ntp0 && mono_ms() - t0 < 30000) vTaskDelay(pdMS_TO_TICKS(250));
        if (timekeep_ntp_sync_count() != ntp0) {
            st_line("NTP", ST_PASS, "p%d sinkron NTP", k + 1);
        } else {
            int st = 0;
            bool hd = false;
            int64_t dt = 0;
            wifi_http_probe(&st, &hd, &dt);
            st_line("NTP", ST_WARN, "p%d NTP belum sinkron 30 s (UDP 123 diblokir?). Cadangan HTTP Date: %s", k + 1, hd ? "ada" : "tidak ada");
        }
        check_mqtt(k + 1);
        wifi_disconnect();
    }
}

static void write_report(void)
{
    if (!sdcard_ok() || !s_rep) return;
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    FILE *f = fopen(SELFTEST_FILE, "w");
    if (f) { fputs(s_rep, f); fflush(f); fsync(fileno(f)); fclose(f); }
    sd_unlock();
}

void run_selftest(bool once)
{
    s_rep = calloc(1, 8192);
    s_rep_len = 0;
    s_fail = s_warn = 0;
    char hdr[160];
    int64_t ep = 0;
    uint8_t src;
    timekeep_get(&ep, &src);
    snprintf(hdr, sizeof(hdr), "== CEK BOARD  hw=%c  node=%s  fw=%s  boot=%lu  t_src=%s ==\n", board_hw_id(), g_cfg.node_id,
             A03_FW_VERSION, (unsigned long)nodeinfo_boot(), tsrc_name(src));
    rep_add(hdr);
    led_set_test(true);                      /* pola uji LED: merah, hijau, biru. Kalau tidak terlihat: led=plain */
    check_sys();
    check_cfg();
    check_sd();
    board_init();
    board_selftest_i2c();
    led_set_test(false);
    board_selftest_power_mq();
    check_ir();
    check_servo();
    check_net();
    char sum[96];
    snprintf(sum, sizeof(sum), "HASIL   %s  %d FAIL, %d WARN\n", s_fail ? "FAIL" : (s_warn ? "WARN" : "PASS"), s_fail, s_warn);
    rep_add(sum);
    health_print_active();
    write_report();
    events_emit(s_fail ? LVL_FAIL : (s_warn ? LVL_WARN : LVL_INFO), "SELFTEST", NULL, sum, NULL);
    free(s_rep);
    s_rep = NULL;
    ESP_LOGI(TAG, "hasil tersimpan di %s", SELFTEST_FILE);
    if (once) {
        printf("Langkah 0 sekali selesai. Kembali ke run=%s dalam 30 s.\n", run_name(g_cfg.run));
        vTaskDelay(pdMS_TO_TICKS(30000));
        events_flush(2000);
        esp_restart();
    }
    for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
}
