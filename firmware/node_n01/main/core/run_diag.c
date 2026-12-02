/* run_diag.c - uji diagnostik pilihan (run=diag). Spesifikasi bagian 13.4.
 *
 * Langkah dipilih lewat diag_steps= di CONFIG.TXT, dipisah koma. Langkah yang tidak ditulis dilewati.
 * Urutan jalan selalu tetap (bootloop, mqoff, adcnoise, servooff, ir, ports, eapreason, brownout),
 * tidak tergantung urutan penulisan, supaya langkah yang menyalakan servo atau Wi-Fi tidak mengganggu
 * langkah yang butuh kondisi diam.
 *
 * Setiap baris hasil langsung ditambahkan ke /SYS/DIAG.TXT (append), jadi hasil tetap ada walaupun node
 * reset di tengah uji (bootloop dan brownout memang bisa membuat node reset).
 *
 * Hasil per langkah: PASS, WARN, FAIL, SKIP, atau UKUR (firmware tidak bisa menilai sendiri, hasilnya
 * dari pengukuran multimeter atau pengamatan yang dicatat pengguna).
 */
#include "run.h"
#include "config.h"
#include "board_api.h"
#include "sampler.h"
#include "servo.h"
#include "irraw.h"
#include "wifi_sta.h"
#include "timekeep.h"
#include "nodeinfo.h"
#include "sdcard.h"
#include "health.h"
#include "events.h"
#include "driver/gpio.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>

#define DIAG_FILE      SD_BASE "/SYS/DIAG.TXT"
#define DIAG_MQ_FILE   SD_BASE "/SYS/DIAG_MQ.CSV"
#define DIAG_BOOT_ST   SD_BASE "/SYS/DIAG_BOOT.ST"
#define DIAG_BOOT_CSV  SD_BASE "/SYS/DIAG_BOOT.CSV"
#define DIAG_BO_ST     SD_BASE "/SYS/DIAG_BO.ST"

typedef enum { R_PASS = 0, R_WARN, R_FAIL, R_SKIP, R_UKUR } dres_t;
static const char *s_rname[] = {"PASS", "WARN", "FAIL", "SKIP", "UKUR"};
static int s_n[5];

typedef struct { const char *name; const char *desc; } step_t;
static const step_t s_steps[] = {
    {"bootloop",  "catat bacaan pertama tiap SHT31 di setiap boot (uji T2), restart otomatis diag_reboots kali"},
    {"mqoff",     "heater ON lalu MQ_EN=0: apakah keluaran MQ turun, lantai tegangan, usulan mq_off_mv. Tahan untuk diukur"},
    {"adcnoise",  "simpangan baku MQ untuk N = 1 sampai 128 cuplikan, dasar memilih mq_samples"},
    {"servooff",  "SERVO_EN=0 dan PWM LOW ditahan untuk diukur, lalu servo dinyalakan dan disapu (kalau servo=1)"},
    {"ir",        "loopback IR 20 kali (kertas putih 5 sampai 10 cm di depan LED dan TSOP)"},
    {"ports",     "per profil Wi-Fi: DNS broker, TCP ke diag_ports, NTP UDP 123, HTTP generate_204"},
    {"eapreason", "login EAP dengan username PALSU, catat kode alasan penolakan (bukan akun asli)"},
    {"brownout",  "beban penuh bersamaan (Wi-Fi, servo, IR, heater) selama diag_load_s, reset brownout dicek di boot berikutnya"},
};
#define N_STEPS (sizeof(s_steps) / sizeof(s_steps[0]))

/* ---------- laporan ---------- */
static void file_append(const char *path, const char *line)
{
    if (!sdcard_ok()) return;
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    FILE *f = fopen(path, "a");
    if (f) { fputs(line, f); fflush(f); fsync(fileno(f)); fclose(f); }
    sd_unlock();
}

static void rep(const char *line)
{
    printf("%s", line);
    file_append(DIAG_FILE, line);
}

static void dl(const char *step, dres_t r, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void dl(const char *step, dres_t r, const char *fmt, ...)
{
    char msg[220], line[260];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(line, sizeof(line), "%-9s %-4s  %s\n", step, s_rname[r], msg);
    rep(line);
    s_n[r]++;
}

static void dn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void dn(const char *fmt, ...)
{
    char msg[220], line[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(line, sizeof(line), "                %s\n", msg);
    rep(line);
}

/* Instruksi untuk pengguna: hanya ke konsol, tidak ke file */
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

static void hold(int seconds, const char *what)
{
    for (int s = seconds; s > 0; s--) {
        if (s % 10 == 0 || s <= 3) say("  [%s] sisa %d s\n", what, s);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ---------- pilihan langkah ---------- */
static bool tok_eq(const char *a, size_t na, const char *b) { return strlen(b) == na && !strncasecmp(a, b, na); }

static bool has_step(const char *name)
{
    const char *p = g_cfg.diag_steps;
    while (*p) {
        while (*p == ',' || *p == ' ') p++;
        const char *e = p;
        while (*e && *e != ',' && *e != ' ') e++;
        if (e > p && tok_eq(p, (size_t)(e - p), name)) return true;
        p = e;
    }
    return false;
}

static void check_unknown(void)
{
    const char *p = g_cfg.diag_steps;
    while (*p) {
        while (*p == ',' || *p == ' ') p++;
        const char *e = p;
        while (*e && *e != ',' && *e != ' ') e++;
        if (e > p) {
            bool ok = false;
            for (size_t i = 0; i < N_STEPS; i++) if (tok_eq(p, (size_t)(e - p), s_steps[i].name)) ok = true;
            if (!ok) dl("?", R_SKIP, "langkah '%.*s' tidak dikenal", (int)(e - p), p);
        }
        p = e;
    }
}

static void print_help(void)
{
    say("\nLangkah run=diag yang tersedia (tulis di diag_steps=, dipisah koma):\n");
    for (size_t i = 0; i < N_STEPS; i++) say("  %-9s %s\n", s_steps[i].name, s_steps[i].desc);
    say("Contoh: diag_steps=mqoff,servooff,ports\n\n");
}

/* ---------- bootloop ---------- */
static bool read_state(const char *path, int *a, int *b)
{
    bool ok = false;
    sd_lock();
    FILE *f = fopen(path, "r");
    if (f) { ok = fscanf(f, "%d,%d", a, b) == 2; fclose(f); }
    sd_unlock();
    return ok;
}

static void write_state(const char *path, int a, int b)
{
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%d,%d\n", a, b); fflush(f); fsync(fileno(f)); fclose(f); }
    sd_unlock();
}

static void bootloop_summary(int total)
{
    int fail_first[MAX_TH] = {0}, fail_second[MAX_TH] = {0}, n = 0;
    char resets[160] = "";
    sd_lock();
    FILE *f = fopen(DIAG_BOOT_CSV, "r");
    char line[256];
    long start = 0;
    if (f) {   /* cari awal sesi terakhir */
        long pos = 0;
        while (fgets(line, sizeof(line), f)) {
            if (!strncmp(line, "# mulai", 7)) start = ftell(f);
            pos = ftell(f);
        }
        (void)pos;
        fseek(f, start, SEEK_SET);
        while (fgets(line, sizeof(line), f)) {
            if (line[0] == '#' || line[0] == 'n') continue;
            /* n,boot,reset,info,q1;q1..,q2;q2.. */
            char *fld[6] = {0};
            int k = 0;
            fld[k++] = line;
            for (char *c = line; *c && k < 6; c++) if (*c == ',') { *c = 0; fld[k++] = c + 1; }
            if (k < 6) continue;
            n++;
            if (!strstr(resets, fld[2]) && strlen(resets) + strlen(fld[2]) + 2 < sizeof(resets)) {
                if (resets[0]) strcat(resets, " ");
                strcat(resets, fld[2]);
            }
            char *q1 = fld[4], *q2 = fld[5];
            for (int i = 0; i < MAX_TH && q1 && *q1; i++) {
                int a = atoi(q1);
                if (a != Q_OK && a != Q_RETRY && a != Q_NOCFG) fail_first[i]++;
                q1 = strchr(q1, ';');
                if (q1) q1++;
            }
            for (int i = 0; i < MAX_TH && q2 && *q2; i++) {
                int a = atoi(q2);
                if (a != Q_OK && a != Q_RETRY && a != Q_NOCFG) fail_second[i]++;
                q2 = strchr(q2, ';');
                if (q2) q2++;
            }
        }
        fclose(f);
    }
    sd_unlock();
    int bad = 0;
    for (int i = 0; i < board_th_count(); i++) {
        if (!board_th_configured(i)) continue;
        dn("t%d: bacaan pertama gagal %d/%d boot, bacaan kedua gagal %d/%d", i, fail_first[i], n, fail_second[i], n);
        bad += fail_first[i] + fail_second[i];
    }
    dn("jenis reset yang tercatat: %s", resets[0] ? resets : "-");
    dl("bootloop", bad ? R_FAIL : R_PASS, "%d boot tercatat (target %d), rincian di %s", n, total, DIAG_BOOT_CSV);
}

/* Kembali true kalau langkah lain boleh dilanjutkan di boot ini */
static bool step_bootloop(void)
{
    int n = 0, total = g_cfg.diag_reboots;
    if (!sdcard_ok()) {     /* tanpa SD hitungan boot tidak bisa disimpan: restart akan berulang tanpa akhir */
        dl("bootloop", R_SKIP, "kartu SD tidak ter-mount, hitungan boot tidak bisa disimpan");
        return true;
    }
    bool have = read_state(DIAG_BOOT_ST, &n, &total);
    if (have && n >= total) {
        dl("bootloop", R_SKIP, "sudah selesai %d/%d. Hapus /SYS/DIAG_BOOT.ST untuk mengulang", n, total);
        return true;
    }
    if (!have) {
        n = 0;
        total = g_cfg.diag_reboots;
        bool newf = !file_exists(DIAG_BOOT_CSV);
        if (newf) file_append(DIAG_BOOT_CSV, "n,boot,reset,info,q_pertama,q_kedua\n");
        char hdr[96];
        snprintf(hdr, sizeof(hdr), "# mulai boot=%lu target=%d\n", (unsigned long)nodeinfo_boot(), total);
        file_append(DIAG_BOOT_CSV, hdr);
    }
    char info[120];
    board_diag_boot_info(info, sizeof(info));
    char q1s[32] = "", q2s[32] = "";
    for (int i = 0; i < board_th_count(); i++) {
        float t, rh;
        uint8_t a = board_read_th(i, &t, &rh);
        uint8_t b = board_read_th(i, &t, &rh);
        char x[8];
        snprintf(x, sizeof(x), "%s%u", i ? ";" : "", a);
        strncat(q1s, x, sizeof(q1s) - strlen(q1s) - 1);
        snprintf(x, sizeof(x), "%s%u", i ? ";" : "", b);
        strncat(q2s, x, sizeof(q2s) - strlen(q2s) - 1);
    }
    n++;
    char line[256];
    snprintf(line, sizeof(line), "%d,%lu,%s,%s,%s,%s\n", n, (unsigned long)nodeinfo_boot(), nodeinfo_reset_str(), info, q1s, q2s);
    file_append(DIAG_BOOT_CSV, line);
    write_state(DIAG_BOOT_ST, n, total);
    say("bootloop %d/%d: reset=%s %s q_pertama=%s q_kedua=%s\n", n, total, nodeinfo_reset_str(), info, q1s, q2s);
    if (n < total) {
        if (g_cfg.diag_auto_restart) {
            say("Restart otomatis dalam 3 s (diag_auto_restart=1). Langkah lain dijalankan setelah %d boot selesai.\n", total);
            vTaskDelay(pdMS_TO_TICKS(3000));
            events_flush(2000);
            esp_restart();
        }
        say("Tekan RST atau cabut-pasang daya (baterai dilepas) untuk boot berikutnya. Langkah lain menunggu sampai %d boot.\n", total);
        for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
    }
    bootloop_summary(total);
    return true;
}

/* ---------- mqoff ---------- */
static void mq_row(const char *fase, double t_s, const float *mv, const uint8_t *q)
{
    int32_t v5d = -1, v5a = -1;
    board_read_vmon(&v5d, &v5a);
    char line[160];
    int o = snprintf(line, sizeof(line), "%.1f,%s", t_s, fase);
    for (int i = 0; i < MAX_MQ; i++) {
        bool val = (q[i] == Q_OK || q[i] == Q_RETRY || q[i] == Q_RANGE);
        if (val) o += snprintf(line + o, sizeof(line) - o, ",%.1f", mv[i]);
        else o += snprintf(line + o, sizeof(line) - o, ",");
    }
    if (v5d >= 0) snprintf(line + o, sizeof(line) - o, ",%ld,%ld\n", (long)v5d, (long)v5a);
    else snprintf(line + o, sizeof(line) - o, ",,\n");
    file_append(DIAG_MQ_FILE, line);
}

static void step_mqoff(void)
{
    const int pre_s = 20, last_n = 10;
    const int off_s = g_cfg.diag_hold_s < 20 ? 20 : g_cfg.diag_hold_s;
    if (!file_exists(DIAG_MQ_FILE)) file_append(DIAG_MQ_FILE, "t_s,fase,mq0_mv,mq1_mv,v5d_mv,v5a_mv\n");
    char hdr[96];
    snprintf(hdr, sizeof(hdr), "# mqoff boot=%lu off_mv=%d samples=%d\n", (unsigned long)nodeinfo_boot(), g_cfg.mq_off_mv, g_cfg.mq_samples);
    file_append(DIAG_MQ_FILE, hdr);

    say("\n== mqoff: heater ON %d s (acuan), lalu MQ_EN=0 selama %d s ==\n", pre_s, off_s);
    mq_heater_set(true);
    int64_t t0 = mono_ms();
    double acc[MAX_MQ] = {0};
    int nacc[MAX_MQ] = {0};
    for (int s = 0; s < pre_s; s++) {
        float mv[MAX_MQ] = {0}, sd;
        uint8_t q[MAX_MQ];
        for (int i = 0; i < MAX_MQ; i++) {
            q[i] = board_read_mq(i, &mv[i], &sd);
            if (s >= pre_s - last_n && (q[i] == Q_OK || q[i] == Q_RETRY || q[i] == Q_RANGE)) { acc[i] += mv[i]; nacc[i]++; }
        }
        mq_row("ON", (mono_ms() - t0) / 1000.0, mv, q);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    float base[MAX_MQ];
    for (int i = 0; i < MAX_MQ; i++) base[i] = nacc[i] ? (float)(acc[i] / nacc[i]) : NAN;

    mq_heater_set(false);
    int64_t toff = mono_ms();
    say("\nMQ_EN = 0 SEKARANG. Ukur dengan multimeter (ke GND) selama %d s:\n"
        "  1. VCC modul MQ (J11/J12 pin 1)  harus ~0 V\n"
        "  2. source Q4 (rel +5VA)          ~5 V\n"
        "  3. gate Q4                       harus sama dengan source (Vgs ~0)\n"
        "  4. drain Q4 (rel +5VD)           harus ~0 V\n"
        "Tafsiran: VCC modul 4,3 sampai 4,6 V = arus lewat body diode (Q4 terbalik atau footprint tidak cocok).\n"
        "          VCC ~5 V dan gate jauh di bawah source = pull-up R19 ke rel yang mati (cek rework +5VA).\n"
        "          VCC ~5 V, gate = source, drain ~0 V = modul dicatu dari jalur lain.\n\n", off_s);
    int64_t t_below[MAX_MQ] = {-1, -1};
    float last[MAX_MQ][10];
    int nl = 0;
    float vmin[MAX_MQ] = {INFINITY, INFINITY};
    for (int s = 0; s < off_s; s++) {
        float mv[MAX_MQ] = {0}, sd;
        uint8_t q[MAX_MQ];
        for (int i = 0; i < MAX_MQ; i++) {
            q[i] = board_read_mq(i, &mv[i], &sd);
            bool val = (q[i] == Q_OK || q[i] == Q_RETRY || q[i] == Q_RANGE);
            if (!val) { mv[i] = NAN; continue; }
            if (t_below[i] < 0 && mv[i] < g_cfg.mq_off_mv) t_below[i] = mono_ms() - toff;
            if (mv[i] < vmin[i]) vmin[i] = mv[i];
        }
        for (int i = 0; i < MAX_MQ; i++) last[i][nl % 10] = mv[i];
        nl++;
        mq_row("OFF", (mono_ms() - t0) / 1000.0, mv, q);
        if (s % 10 == 0) say("  OFF %3d s  mq0 %7.1f mV  mq1 %7.1f mV\n", s, mv[0], mv[1]);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    float floor_v[MAX_MQ];
    for (int i = 0; i < MAX_MQ; i++) {
        floor_v[i] = -INFINITY;
        int k = nl < 10 ? nl : 10;
        for (int j = 0; j < k; j++) if (!isnan(last[i][j]) && last[i][j] > floor_v[i]) floor_v[i] = last[i][j];
    }
    bool all_ok = true;
    for (int i = 0; i < MAX_MQ; i++) {
        bool ok = t_below[i] >= 0 && t_below[i] <= 10000;     /* ASUMSI 10 s, spesifikasi 13.3 */
        if (!ok) all_ok = false;
        dn("mq%d: acuan ON %.1f mV, lantai OFF (maks 10 s terakhir) %.1f mV, min %.1f mV, turun < %d mV %s", i, base[i],
           floor_v[i], vmin[i], g_cfg.mq_off_mv, t_below[i] >= 0 ? "" : "TIDAK PERNAH");
        if (t_below[i] >= 0) dn("     turun setelah %.1f s", t_below[i] / 1000.0);
    }
    if (!all_ok) {
        dl("mqoff", R_FAIL, "MQ_EN=0 tidak mematikan modul MQ dalam 10 s. Data heater (heat_s, q=8) hanya mencerminkan perintah");
    } else {
        float fl = fmaxf(floor_v[0], floor_v[1]);
        float live = fminf(base[0], base[1]);
        float gap = live - fl;
        if (gap < 30.0f) {     /* ASUMSI: celah < 30 mV tidak cukup untuk membedakan mati dan hidup */
            dl("mqoff", R_WARN, "MQ_EN bekerja, tapi celah lantai OFF (%.0f mV) ke acuan ON terendah (%.0f mV) hanya %.0f mV. Cek RL modul", fl, live, gap);
        } else {
            int sug = (int)(fl + gap / 3.0f + 0.5f);
            dl("mqoff", R_PASS, "MQ_EN memutus modul. Usulan mq_off_mv=%d (lantai %.0f + 1/3 celah %.0f mV, ASUMSI)", sug, fl, gap);
        }
    }
    dn("data per detik: %s", DIAG_MQ_FILE);
    dl("mqoff", R_UKUR, "catat hasil multimeter (VCC modul, gate/source/drain Q4) di logbook");
}

/* ---------- adcnoise ---------- */
static void step_adcnoise(void)
{
    static const int Ns[] = {1, 4, 8, 16, 32, 64, 128};
    const int K = 20;
    mq_heater_set(true);
    say("\n== adcnoise: %d bacaan per N, heater ON ==\n", K);
    dn("heater menyala %lld s di boot ini. Keluaran MQ135 masih bergeser selama pemanasan: hasil ini mengukur derau", (long long)(mq_heater_on_ms() / 1000));
    dn("jangka pendek, bukan kestabilan. Untuk angka final, jalankan setelah node menyala lama (misalnya setelah logger)");
    int orig = g_cfg.mq_samples;
    float sig[MAX_MQ][sizeof(Ns) / sizeof(Ns[0])];
    dn("   N  ms/baca  mq0_rata  mq0_s_antar  mq0_sd_dalam  mq1_rata  mq1_s_antar  mq1_sd_dalam");
    for (size_t a = 0; a < sizeof(Ns) / sizeof(Ns[0]); a++) {
        g_cfg.mq_samples = Ns[a];
        double m[MAX_MQ] = {0}, m2[MAX_MQ] = {0}, sdin[MAX_MQ] = {0};
        int n[MAX_MQ] = {0};
        int64_t t0 = mono_ms();
        for (int k = 0; k < K; k++) {
            for (int i = 0; i < MAX_MQ; i++) {
                float mv, sd;
                uint8_t q = board_read_mq(i, &mv, &sd);
                if (q == Q_OK || q == Q_RETRY) { m[i] += mv; m2[i] += (double)mv * mv; sdin[i] += sd; n[i]++; }
            }
        }
        float ms = (float)(mono_ms() - t0) / (K * MAX_MQ);
        float mean[MAX_MQ], s_ant[MAX_MQ], s_in[MAX_MQ];
        for (int i = 0; i < MAX_MQ; i++) {
            if (n[i] < 2) { mean[i] = s_ant[i] = s_in[i] = NAN; sig[i][a] = NAN; continue; }
            mean[i] = (float)(m[i] / n[i]);
            double var = (m2[i] - m[i] * m[i] / n[i]) / (n[i] - 1);
            s_ant[i] = (float)sqrt(var > 0 ? var : 0);
            s_in[i] = (float)(sdin[i] / n[i]);
            sig[i][a] = s_ant[i];
        }
        dn("%4d %8.1f %9.1f %12.2f %13.2f %9.1f %12.2f %13.2f", Ns[a], ms, mean[0], s_ant[0], s_in[0], mean[1], s_ant[1], s_in[1]);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    g_cfg.mq_samples = orig;
    /* N terkecil yang simpangan antarbacaannya <= 1,25 x nilai di N=128 untuk kedua kanal (ASUMSI aturan pilih) */
    int pick = -1;
    size_t last = sizeof(Ns) / sizeof(Ns[0]) - 1;
    for (size_t a = 0; a <= last && pick < 0; a++) {
        bool ok = true;
        for (int i = 0; i < MAX_MQ; i++) if (isnan(sig[i][a]) || isnan(sig[i][last]) || sig[i][a] > 1.25f * sig[i][last] + 0.05f) ok = false;
        if (ok) pick = Ns[a];
    }
    if (pick > 0) dl("adcnoise", R_PASS, "N terkecil dengan s_antar <= 1,25 x nilai N=128: %d (ASUMSI aturan pilih, sekarang mq_samples=%d)", pick, orig);
    else dl("adcnoise", R_WARN, "tidak ada N yang memenuhi aturan, atau kanal tidak terbaca. Lihat tabel");
    dn("s_antar = simpangan baku antar %d bacaan (yang masuk data). sd_dalam = rata-rata sd cuplikan dalam satu bacaan", K);
}

/* ---------- servooff ---------- */
static void step_servooff(void)
{
    servo_release();
    gpio_set_level(PIN_SERVO_EN, 0);
    if (servo_last_us() < 0) gpio_set_level(PIN_SERVO_PWM, 0);
    say("\n== servooff: SERVO_EN=0 dan PWM LOW, ditahan %d s ==\n"
        "Ukur dengan multimeter (ke GND):\n"
        "  1. VCC servo (J15 pin 2)      harus ~0 V\n"
        "  2. source Q2 (rel +5VA)       ~5 V\n"
        "  3. gate Q2                    harus sama dengan source (Vgs ~0)\n"
        "Dengarkan: servo harus diam dan tidak berdengung.\n"
        "Tafsiran sama dengan mqoff: 4,3 sampai 4,6 V = body diode, ~5 V dengan gate rendah = pull-up R12 ke rel mati.\n\n",
        g_cfg.diag_hold_s);
    hold(g_cfg.diag_hold_s, "servooff");
    dl("servooff", R_UKUR, "catat VCC servo, gate/source Q2, dan ada tidaknya dengung saat SERVO_EN=0");
    if (!g_cfg.servo) {
        dl("servooff", R_SKIP, "servo=0: bagian servo menyala tidak dijalankan");
        return;
    }
    servo_init();
    int mid = (g_cfg.servo_min_us + g_cfg.servo_max_us) / 2;
    say("SERVO_EN=1, posisi tengah %d us, ditahan 5 s. Servo harus diam di posisinya.\n", mid);
    servo_aim(mid);
    vTaskDelay(pdMS_TO_TICKS(5000));
    say("Sapu %d -> %d -> %d us.\n", g_cfg.servo_min_us, g_cfg.servo_max_us, mid);
    servo_aim(g_cfg.servo_min_us);
    vTaskDelay(pdMS_TO_TICKS(800));
    servo_aim(g_cfg.servo_max_us);
    vTaskDelay(pdMS_TO_TICKS(800));
    servo_aim(mid);
    servo_release();
    dl("servooff", R_UKUR, "catat: servo bergerak penuh %d sampai %d us, diam saat ditahan, tidak reset", g_cfg.servo_min_us, g_cfg.servo_max_us);
}

/* ---------- ir ---------- */
static void step_ir(void)
{
    if (irraw_init() != ESP_OK) { dl("ir", R_FAIL, "RMT gagal diinisialisasi"); return; }
    const int N = 20;
    int ok = 0;
    for (int i = 0; i < N; i++) {
        if (irraw_loopback() >= 5) ok++;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    dl("ir", ok >= 18 ? R_PASS : (ok > 0 ? R_WARN : R_FAIL), "loopback %d/%d (butuh kertas putih 5 sampai 10 cm di depan LED dan TSOP)", ok, N);
}

/* ---------- ports ---------- */
static bool broker_host(char *host, size_t hsz)
{
    const char *u = g_cfg.mqtt_uri;
    if (!strncmp(u, "mqtts://", 8)) u += 8;
    else if (!strncmp(u, "wss://", 6)) u += 6;
    else return false;
    size_t n = strcspn(u, ":/");
    if (n == 0 || n >= hsz) return false;
    memcpy(host, u, n);
    host[n] = 0;
    return true;
}

static bool tcp_try(const struct sockaddr_in *base, int port, int *ms)
{
    struct sockaddr_in sa = *base;
    sa.sin_port = htons(port);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return false;
    int64_t t0 = mono_ms();
    bool ok = false;
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    int c = connect(s, (struct sockaddr *)&sa, sizeof(sa));
    if (c == 0) ok = true;
    else if (errno == EINPROGRESS) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(s, &wf);
        struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
        if (select(s + 1, NULL, &wf, NULL, &tv) > 0) {
            int err = 0;
            socklen_t len = sizeof(err);
            getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
            ok = (err == 0);
        }
    }
    close(s);
    *ms = (int)(mono_ms() - t0);
    return ok;
}

/* Satu permintaan SNTP (mode client) langsung lewat UDP, tidak lewat modul SNTP */
static bool ntp_try(const char *server, int *ms)
{
    if (!server[0]) return false;
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *res = NULL;
    if (getaddrinfo(server, "123", &hints, &res) != 0 || !res) return false;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) { freeaddrinfo(res); return false; }
    struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    uint8_t pkt[48] = {0};
    pkt[0] = 0x23;    /* LI 0, versi 4, mode 3 (client) */
    int64_t t0 = mono_ms();
    bool ok = false;
    if (sendto(s, pkt, sizeof(pkt), 0, res->ai_addr, res->ai_addrlen) == sizeof(pkt)) {
        uint8_t r[48];
        int n = recvfrom(s, r, sizeof(r), 0, NULL, NULL);
        ok = n >= 48 && (r[0] & 0x07) == 4 && (r[40] | r[41] | r[42] | r[43]) != 0;
    }
    *ms = (int)(mono_ms() - t0);
    close(s);
    freeaddrinfo(res);
    return ok;
}

static void step_ports(void)
{
    if (!config_wifi_enabled()) { dl("ports", R_SKIP, "wifi1_ssid kosong"); return; }
    char host[96] = "";
    bool have_host = broker_host(host, sizeof(host));
    if (!have_host) dn("mqtt_uri kosong atau bukan mqtts:// / wss://: uji port broker dilewati, NTP dan HTTP tetap diuji");
    wifi_init();
    for (int k = 0; k < 2; k++) {
        if (!g_cfg.wifi[k].ssid[0]) continue;
        say("\n== ports: profil %d (%s) ==\n", k + 1, g_cfg.wifi[k].ssid);
        wifi_test_t t;
        wifi_test_profile(k, &t);
        if (!t.got_ip || t.portal) {
            dl("ports", k == 0 ? R_FAIL : R_WARN, "p%d %s: %s (alasan %d)", k + 1, g_cfg.wifi[k].ssid, t.msg, t.reason);
            wifi_disconnect();
            continue;
        }
        dn("p%d %s: tersambung, RSSI %d dBm", k + 1, g_cfg.wifi[k].ssid, t.rssi);
        int n_ok = 0, n_try = 0;
        bool p8883 = false;
        if (have_host) {
            struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *res = NULL;
            if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
                dn("DNS %s: GAGAL", host);
            } else {
                struct sockaddr_in sa = *(struct sockaddr_in *)res->ai_addr;
                freeaddrinfo(res);
                char ip[16];
                inet_ntoa_r(sa.sin_addr, ip, sizeof(ip));
                dn("DNS %s: %s", host, ip);
                const char *p = g_cfg.diag_ports;
                while (*p) {
                    while (*p == ',' || *p == ' ') p++;
                    int port = atoi(p);
                    while (*p && *p != ',') p++;
                    if (port <= 0 || port > 65535) continue;
                    int ms = 0;
                    bool ok = tcp_try(&sa, port, &ms);
                    n_try++;
                    if (ok) n_ok++;
                    if (port == 8883 && ok) p8883 = true;
                    dn("TCP %5d: %s (%d ms)", port, ok ? "TERBUKA" : "tertutup/timeout", ms);
                }
            }
        }
        int ms1 = 0, ms2 = 0;
        bool n1 = ntp_try(g_cfg.ntp1, &ms1), n2 = ntp_try(g_cfg.ntp2, &ms2);
        dn("NTP UDP 123 %s: %s (%d ms), %s: %s (%d ms)", g_cfg.ntp1, n1 ? "OK" : "gagal", ms1, g_cfg.ntp2, n2 ? "OK" : "gagal", ms2);
        int st = 0;
        bool hd = false;
        int64_t dt = 0;
        esp_err_t he = wifi_http_probe(&st, &hd, &dt);
        dn("HTTP generate_204: %s, header Date %s", he == ESP_OK ? (st == 204 ? "204" : "bukan 204") : "gagal", hd ? "ada" : "tidak ada");
        if (!have_host) dl("ports", (n1 || n2) ? R_PASS : R_WARN, "p%d: NTP %s", k + 1, (n1 || n2) ? "OK" : "diblokir (cadangan HTTP Date dipakai)");
        else if (p8883) dl("ports", R_PASS, "p%d: 8883 terbuka, NTP %s", k + 1, (n1 || n2) ? "OK" : "diblokir");
        else if (n_ok > 0) dl("ports", R_WARN, "p%d: 8883 tertutup, port lain terbuka. MQTT lewat wss:// butuh perubahan firmware kecil", k + 1);
        else dl("ports", R_FAIL, "p%d: semua port broker yang dicoba tertutup (%d port)", k + 1, n_try);
        wifi_disconnect();
    }
}

/* ---------- eapreason ---------- */
static void step_eapreason(void)
{
    int k = config_eap_profile();
    if (k < 0) { dl("eapreason", R_SKIP, "tidak ada profil eap"); return; }
    cfg_t *c = &g_cfg;
    if (!strcasecmp(c->diag_eap_user, c->eap_user)) {
        dl("eapreason", R_SKIP, "diag_eap_user sama dengan eap_user: uji dibatalkan supaya akun asli tidak terkena");
        return;
    }
    char o_user[64], o_anon[64], o_pass[64];
    str_copy(o_user, c->eap_user, sizeof(o_user));
    str_copy(o_anon, c->eap_anon, sizeof(o_anon));
    str_copy(o_pass, c->eap_pass, sizeof(o_pass));
    const char *at = strchr(o_anon, '@');
    if (at) snprintf(c->eap_anon, sizeof(c->eap_anon), "%.31s%.32s", c->diag_eap_user, at);
    else str_copy(c->eap_anon, c->diag_eap_user, sizeof(c->eap_anon));
    str_copy(c->eap_user, c->diag_eap_user, sizeof(c->eap_user));
    str_copy(c->eap_pass, "a03-diag-salah", sizeof(c->eap_pass));
    say("\n== eapreason: login %s dengan username PALSU '%s' (identitas luar '%s'), 2 kali, jeda 15 s ==\n",
        c->wifi[k].ssid, c->eap_user, c->eap_anon);
    wifi_init();
    int reasons[2] = {0, 0};
    hcode_t codes[2] = {H_COUNT, H_COUNT};
    bool vis = true, ip = false;
    for (int a = 0; a < 2; a++) {
        wifi_test_t t;
        wifi_test_profile(k, &t);
        reasons[a] = t.reason;
        codes[a] = t.code;
        if (!t.visible) vis = false;
        if (t.got_ip) ip = true;
        dn("percobaan %d: %s (alasan %d)", a + 1, t.msg, t.reason);
        wifi_disconnect();
        if (!vis) break;
        if (a == 0) vTaskDelay(pdMS_TO_TICKS(15000));
    }
    str_copy(c->eap_user, o_user, sizeof(c->eap_user));
    str_copy(c->eap_anon, o_anon, sizeof(c->eap_anon));
    str_copy(c->eap_pass, o_pass, sizeof(c->eap_pass));
    memset(o_pass, 0, sizeof(o_pass));
    if (!vis) { dl("eapreason", R_SKIP, "SSID %s tidak terlihat", c->wifi[k].ssid); return; }
    if (ip) { dl("eapreason", R_WARN, "jaringan MENERIMA kredensial palsu. Aneh: cek apakah SSID itu benar jaringan Enterprise yang dimaksud"); return; }
    if (codes[0] == H_WIFI_EAP_CA) { dl("eapreason", R_SKIP, "konfigurasi CA EAP salah (E-WIFI-EAP-CA), perbaiki dulu"); return; }
    bool auth = codes[0] == H_WIFI_EAP_FAIL && codes[1] == H_WIFI_EAP_FAIL;
    if (auth) dl("eapreason", R_PASS, "alasan %d/%d dikenali sebagai kredensial ditolak: pelindung akun SSO (jeda 60 menit) akan aktif", reasons[0], reasons[1]);
    else dl("eapreason", R_FAIL, "alasan %d/%d TIDAK dikenali sebagai kredensial ditolak (reason_is_auth). Pelindung akun tidak akan aktif: laporkan angka ini",
            reasons[0], reasons[1]);
}

/* ---------- brownout ---------- */
static volatile bool s_load_run;

static void wifi_load_task(void *arg)
{
    bool conn = (bool)(intptr_t)arg;
    while (s_load_run) {
        if (conn) {
            int st;
            bool hd;
            int64_t dt;
            wifi_http_probe(&st, &hd, &dt);
        } else {
            esp_wifi_scan_start(NULL, true);      /* pindai aktif = probe request, beban pancar Wi-Fi */
            esp_wifi_clear_ap_list();
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    vTaskDelete(NULL);
}

static void step_brownout(void)
{
    file_append(DIAG_BO_ST, "berjalan\n");
    say("\n== brownout: beban penuh %d s. Ukur rel +5V (atau J15 pin 2) dengan multimeter/osiloskop selama uji ==\n", g_cfg.diag_load_s);
    mq_heater_set(true);
    bool ir = irraw_init() == ESP_OK;
    bool conn = false;
    bool wifi = config_wifi_enabled();
    if (wifi) {
        wifi_init();
        wifi_test_t t;
        wifi_test_profile(0, &t);
        conn = t.got_ip && !t.portal;
    }
    if (g_cfg.servo) servo_init();
    s_load_run = true;
    if (wifi) xTaskCreate(wifi_load_task, "diag_wifi", 6144, (void *)(intptr_t)conn, 4, NULL);
    static const int32_t burst[] = {30000, -10000, 30000, -10000, 30000};
    int64_t end = mono_ms() + (int64_t)g_cfg.diag_load_s * 1000;
    bool hi = false;
    while (mono_ms() < end) {
        if (g_cfg.servo) { servo_aim(hi ? g_cfg.servo_max_us : g_cfg.servo_min_us); hi = !hi; }
        if (ir) irraw_send(burst, sizeof(burst) / sizeof(burst[0]), IR_CARRIER_DEF);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    s_load_run = false;
    if (g_cfg.servo) { servo_aim((g_cfg.servo_min_us + g_cfg.servo_max_us) / 2); servo_release(); }
    vTaskDelay(pdMS_TO_TICKS(7000));      /* tunggu task Wi-Fi selesai (probe HTTP timeout 6 s) */
    if (wifi) wifi_disconnect();
    sd_lock();
    remove(DIAG_BO_ST);
    sd_unlock();
    dl("brownout", R_PASS, "tidak ada reset selama %d s beban penuh (Wi-Fi %s, servo %s, IR %s, heater ON)", g_cfg.diag_load_s,
       wifi ? (conn ? "HTTP" : "pindai") : "mati", g_cfg.servo ? "sapu" : "mati", ir ? "ya" : "gagal");
    dl("brownout", R_UKUR, "catat tegangan rel +5V terendah selama uji, dan sumber daya (adaptor/baterai/USB)");
}

/* Hasil uji brownout sebelumnya, kalau node reset di tengahnya */
static bool brownout_pending(void)
{
    if (!file_exists(DIAG_BO_ST)) return false;
    const char *r = nodeinfo_reset_str();
    if (!strcmp(r, "BROWNOUT"))
        dl("brownout", R_FAIL, "uji sebelumnya berakhir dengan reset BROWNOUT: catu tidak kuat menahan beban puncak");
    else
        dl("brownout", R_WARN, "uji sebelumnya terputus oleh reset %s (bukan brownout). Ulangi tanpa menekan RST", r);
    sd_lock();
    remove(DIAG_BO_ST);
    sd_unlock();
    return true;
}

/* ---------- utama ---------- */
void run_diag(void)
{
    memset(s_n, 0, sizeof(s_n));
    board_init();
    int64_t ep = 0;
    uint8_t src = TSRC_NONE;
    timekeep_get(&ep, &src);
    char hdr[300];
    snprintf(hdr, sizeof(hdr), "\n== DIAG  hw=%c  node=%s  fw=%s  boot=%lu  reset=%s  t_src=%s  up=%llds ==\n   langkah: %s\n",
             board_hw_id(), g_cfg.node_id, A03_FW_VERSION, (unsigned long)nodeinfo_boot(), nodeinfo_reset_str(), tsrc_name(src),
             (long long)(mono_ms() / 1000), g_cfg.diag_steps[0] ? g_cfg.diag_steps : "(kosong)");
    rep(hdr);
    if (!g_cfg.diag_steps[0]) {
        print_help();
        dl("diag", R_SKIP, "diag_steps kosong, tidak ada langkah dijalankan");
        for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
    }
    check_unknown();

    bool bo_done = brownout_pending();
    if (has_step("bootloop")) step_bootloop();
    if (has_step("mqoff")) step_mqoff();
    if (has_step("adcnoise")) step_adcnoise();
    if (has_step("servooff")) step_servooff();
    if (has_step("ir")) step_ir();
    if (has_step("ports")) step_ports();
    if (has_step("eapreason")) step_eapreason();
    if (has_step("brownout") && !bo_done) step_brownout();

    mq_heater_set(false);
    servo_release();
    char sum[128];
    snprintf(sum, sizeof(sum), "HASIL     %d PASS, %d WARN, %d FAIL, %d SKIP, %d UKUR\n", s_n[R_PASS], s_n[R_WARN], s_n[R_FAIL],
             s_n[R_SKIP], s_n[R_UKUR]);
    rep(sum);
    events_emit(s_n[R_FAIL] ? LVL_FAIL : (s_n[R_WARN] ? LVL_WARN : LVL_INFO), "DIAG", NULL, sum, NULL);
    say("DIAG SELESAI. Hasil di %s. Heater dan servo dimatikan. Ganti run= lalu tekan RST untuk keluar.\n", DIAG_FILE);
    for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
}
