/* Uji host R2 (SECRET.TXT dua tahap) untuk core/secret.c v1.0.5. NVS diganti peta di RAM, kartu SD diganti
 * folder sementara. Yang dibuktikan: validasi, tidak ada tulis sebagian, hapus file, pesan error tanpa nilai
 * password. Yang TIDAK dibuktikan: perilaku FatFs/NVS sebenarnya (errno read-only di FatFs, wear NVS). */
#include "secret.h"
#include "config.h"
#include "health.h"
#include "nvs.h"
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#undef fopen
#undef remove

static char s_dir[256];
static int s_fail_remove, s_fail_rplus, s_fail_set_at = -1, s_set_count;
FILE *test_fopen(const char *p, const char *m)
{
    char q[512];
    if (!strncmp(p, "/sdcard", 7)) { snprintf(q, sizeof(q), "%s%s", s_dir, p + 7); p = q; }
    if (s_fail_rplus && !strcmp(m, "r+")) { errno = EACCES; return NULL; }
    return fopen(p, m);
}
int test_remove(const char *p)
{
    char q[512];
    if (!strncmp(p, "/sdcard", 7)) { snprintf(q, sizeof(q), "%s%s", s_dir, p + 7); p = q; }
    if (s_fail_remove) { errno = EACCES; return -1; }
    return remove(p);
}
/* ---- NVS di RAM ---- */
#define NV 8
static struct { char k[16]; char v[128]; bool used; } s_nv[NV];
esp_err_t nvs_open(const char *ns, nvs_open_mode_t m, nvs_handle_t *h) { (void)ns; (void)m; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v)
{
    (void)h;
    if (s_set_count++ == s_fail_set_at) return 0x1105;
    for (int i = 0; i < NV; i++) if (s_nv[i].used && !strcmp(s_nv[i].k, k)) { snprintf(s_nv[i].v, sizeof(s_nv[i].v), "%s", v); return ESP_OK; }
    for (int i = 0; i < NV; i++) if (!s_nv[i].used) { s_nv[i].used = true; snprintf(s_nv[i].k, 16, "%s", k); snprintf(s_nv[i].v, sizeof(s_nv[i].v), "%s", v); return ESP_OK; }
    return ESP_FAIL;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *out, size_t *len)
{
    (void)h;
    for (int i = 0; i < NV; i++) if (s_nv[i].used && !strcmp(s_nv[i].k, k)) {
        if (strlen(s_nv[i].v) + 1 > *len) return ESP_ERR_NVS_INVALID_LENGTH;
        strcpy(out, s_nv[i].v); *len = strlen(out) + 1; return ESP_OK;
    }
    return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k)
{
    (void)h;
    for (int i = 0; i < NV; i++) if (s_nv[i].used && !strcmp(s_nv[i].k, k)) { s_nv[i].used = false; return ESP_OK; }
    return ESP_ERR_NVS_NOT_FOUND;
}
static const char *nv(const char *k) { for (int i = 0; i < NV; i++) if (s_nv[i].used && !strcmp(s_nv[i].k, k)) return s_nv[i].v; return NULL; }
/* ---- health: catat semua detail ---- */
static char s_log[64][200]; static int s_nlog;
static char s_all[20000]; static size_t s_alln;   /* semua detail dari semua kasus, untuk cek kebocoran */
static void rec(const char *code, const char *fmt, va_list ap) { char d[160]; vsnprintf(d, sizeof(d), fmt, ap); snprintf(s_log[s_nlog++], 200, "%s %s", code, d); s_alln += snprintf(s_all + s_alln, sizeof(s_all) - s_alln, "%s\n", d); }
static const char *code_name(hcode_t c) { return c == H_CFG_SECRET ? "E-CFG-SECRET" : c == H_CFG_SECRET_NODEL ? "E-CFG-SECRET-NODEL" : c == H_CFG_SECRET_IMPORTED ? "E-CFG-SECRET-IMPORTED" : "?"; }
void health_raise(hcode_t c, const char *fmt, ...) { va_list ap; va_start(ap, fmt); rec(code_name(c), fmt, ap); va_end(ap); }
void health_note(hcode_t c, const char *fmt, ...) { va_list ap; va_start(ap, fmt); rec(code_name(c), fmt, ap); va_end(ap); }

static int npass, nfail;
#define CHECK(c, msg) do { if (c) npass++; else { nfail++; printf("   GAGAL: %s (baris %d)\n", msg, __LINE__); } } while (0)
static char s_path[300];
static void put(const void *data, size_t n) { FILE *f = fopen(s_path, "wb"); fwrite(data, 1, n, f); fclose(f); }
static void puts_file(const char *s) { put(s, strlen(s)); }
static bool exists(void) { return access(s_path, F_OK) == 0; }
static bool logged(const char *sub) { for (int i = 0; i < s_nlog; i++) if (strstr(s_log[i], sub)) return true; return false; }
static void run(const char *label)
{
    s_nlog = 0; s_set_count = 0;
    secret_import(true);
    printf("%-44s file=%s |", label, exists() ? "ADA " : "hilang");
    for (int i = 0; i < s_nlog; i++) printf(" [%s]", s_log[i]);
    printf("\n");
}
static void reset_nv(void) { memset(s_nv, 0, sizeof(s_nv)); nvs_set_str(1, "wifi1_pass", "lama-wifi-1"); nvs_set_str(1, "mqtt_pass", "lama-mqtt"); }

int main(int argc, char **argv)
{
    snprintf(s_dir, sizeof(s_dir), "%s", argc > 2 ? argv[1] : "/tmp");
    snprintf(s_path, sizeof(s_path), "%s/SECRET.TXT", s_dir);
    const char *templ = argc > 2 ? argv[2] : NULL;

    if (templ) {
        reset_nv();
        FILE *t = fopen(templ, "rb"); char b[8192]; size_t n = fread(b, 1, sizeof(b), t); fclose(t); put(b, n);
        run("templat kartu (semua baris ber-#)");
        CHECK(!exists() && logged("IMPORTED tidak ada kunci aktif") && !strcmp(nv("wifi1_pass"), "lama-wifi-1"), "templat: dihapus, NVS tetap");
    }
    reset_nv(); puts_file("# komentar\r\nwifi1_pass=RahasiaBaru1\r\nmqtt_pass=Mqtt-Rahasia\r\n");
    run("dua kunci benar (CRLF)");
    CHECK(!exists() && !strcmp(nv("wifi1_pass"), "RahasiaBaru1") && !strcmp(nv("mqtt_pass"), "Mqtt-Rahasia") && logged("IMPORTED wifi1_pass mqtt_pass"), "benar: diimpor, file hilang");

    reset_nv(); puts_file("wifi1_pass=RahasiaBaru1\nwifi2_pass=pendek\nmqtt_pass=Mqtt-Rahasia\n");
    run("satu baris salah (wifi2 7 karakter)");
    CHECK(exists() && !strcmp(nv("wifi1_pass"), "lama-wifi-1") && !strcmp(nv("mqtt_pass"), "lama-mqtt") && logged("baris 2: wifi2_pass harus 8 sampai 63"), "salah: NVS tidak berubah, file tetap, baris 2");

    reset_nv(); puts_file("wifi1_pass=RahasiaBaru1\n\n# x\nmqtt_pas=Mqtt-Rahasia\n");
    run("kunci salah ketik");
    CHECK(exists() && !strcmp(nv("wifi1_pass"), "lama-wifi-1") && logged("baris 4: kunci mqtt_pas tidak dikenal"), "kunci tak dikenal baris 4");

    reset_nv(); puts_file("P@ssw0rd rahasia=1\n");
    run("password di posisi kunci");
    CHECK(exists() && logged("kunci (tidak sah) tidak dikenal") && !logged("P@ssw0rd"), "nama kunci tidak sah tidak dicetak");

    reset_nv(); puts_file("wifi1_pass=RahasiaBaru1\nwifi1_pass=RahasiaBaru2\n");
    run("kunci ganda");
    CHECK(exists() && !strcmp(nv("wifi1_pass"), "lama-wifi-1") && logged("baris 2: kunci wifi1_pass sudah ditulis di baris 1"), "kunci ganda ditolak");

    reset_nv(); puts_file("wifi1_pass RahasiaBaru1\n");
    run("tanpa tanda =");
    CHECK(exists() && logged("baris 1: tidak ada tanda =") && !logged("RahasiaBaru1"), "tanpa =, nilai tidak dicetak");

    reset_nv(); puts_file("mqtt_pass=\n");
    run("nilai kosong = hapus kunci");
    CHECK(!exists() && nv("mqtt_pass") == NULL && !strcmp(nv("wifi1_pass"), "lama-wifi-1"), "kunci kosong dihapus dari NVS");

    {
        reset_nv();
        char b[1200]; int o = snprintf(b, sizeof(b), "\xEF\xBB\xBF# ");
        for (int i = 0; i < 300; i++) b[o++] = 'k';
        o += snprintf(b + o, sizeof(b) - o, " x=y\r\nwifi2_pass=HotspotHP123\r\n");
        put(b, (size_t)o);
        run("BOM + komentar 300 karakter + kunci");
        CHECK(!exists() && !strcmp(nv("wifi2_pass"), "HotspotHP123"), "komentar panjang tidak memecah baris (cacat v1.0.4)");
    }
    {
        reset_nv();
        const char *s = "wifi1_pass=RahasiaBaru1\r\n";
        unsigned char b[128]; size_t o = 0; b[o++] = 0xFF; b[o++] = 0xFE;
        for (const char *p = s; *p; p++) { b[o++] = (unsigned char)*p; b[o++] = 0; }
        put(b, o);
        run("UTF-16 LE dari Notepad");
        CHECK(exists() && !strcmp(nv("wifi1_pass"), "lama-wifi-1") && logged("byte NUL"), "UTF-16 dikenali");
    }
    { reset_nv(); char z[700] = {0}; put(z, sizeof(z)); run("file berisi nol semua (sisa NODEL)"); CHECK(!exists() && logged("tidak ada kunci aktif"), "file nol dianggap kosong dan dihapus"); }
    { reset_nv(); char *b = malloc(5000); memset(b, '#', 5000); put(b, 5000); free(b); run("file 5000 byte"); CHECK(exists() && logged("lebih dari 4096"), "file terlalu besar"); }
    {
        reset_nv(); char b[200]; memset(b, 0, sizeof(b)); strcpy(b, "eap_pass="); memset(b + 9, 'e', 64); strcat(b, "\n");
        puts_file(b); run("eap_pass 64 karakter"); CHECK(exists() && logged("eap_pass harus 1 sampai 63"), "eap_pass > 63 ditolak");
        memset(b, 0, sizeof(b)); strcpy(b, "mqtt_pass="); memset(b + 10, 'm', 95); strcat(b, "\n");
        puts_file(b); run("mqtt_pass 95 karakter"); CHECK(!exists() && nv("mqtt_pass") && strlen(nv("mqtt_pass")) == 95, "mqtt_pass 95 diterima");
        char out[96];
        CHECK(secret_get("mqtt_pass", out, sizeof(((cfg_t *)0)->mqtt_pass)) && strlen(out) == 95, "nilai 95 terbaca kembali ke buffer cfg (cacat v1.0.4: terbaca kosong)");
        memset(b, 0, sizeof(b)); strcpy(b, "mqtt_pass="); memset(b + 10, 'm', 96); strcat(b, "\n");
        puts_file(b); run("mqtt_pass 96 karakter"); CHECK(exists() && logged("mqtt_pass harus 1 sampai 95"), "mqtt_pass > 95 ditolak");
    }
    reset_nv(); puts_file("wifi1_pass=RahasiaBaru1\n"); s_fail_remove = 1; s_fail_rplus = 1;
    run("file read-only (r+ dan remove gagal)");
    CHECK(exists() && !strcmp(nv("wifi1_pass"), "RahasiaBaru1") && logged("IMPORTED wifi1_pass") && logged("NODEL remove gagal, errno 13") && logged("TIDAK bisa ditimpa"), "NODEL dengan errno");
    s_fail_rplus = 0;
    puts_file("wifi1_pass=RahasiaBaru1\n");
    run("remove gagal, isi bisa ditimpa");
    { FILE *f = fopen(s_path, "rb"); int c, nz = 0; while ((c = fgetc(f)) != EOF) if (c) nz++; fclose(f); CHECK(nz == 0 && logged("sudah ditimpa nol"), "isi ditimpa nol walau remove gagal"); }
    s_fail_remove = 0;
    run("boot berikutnya (file nol tersisa)");
    CHECK(!exists(), "file nol terhapus di boot berikutnya");

    reset_nv(); puts_file("wifi1_pass=RahasiaBaru1\nwifi2_pass=HotspotHP123\n"); s_fail_set_at = 1;
    run("NVS gagal di kunci kedua");
    CHECK(exists() && logged("NVS gagal untuk wifi2_pass (baris 2)"), "NVS gagal: file dibiarkan, baris disebut");
    s_fail_set_at = -1;

    /* tidak ada nilai password di log mana pun */
    const char *secrets[] = {"RahasiaBaru1", "RahasiaBaru2", "Mqtt-Rahasia", "HotspotHP123", "pendek", "eeeeeeee", "mmmmmmmm"};
    bool leak = false;
    for (size_t k = 0; k < sizeof(secrets) / sizeof(secrets[0]); k++) if (strstr(s_all, secrets[k])) leak = true;
    CHECK(!leak && s_alln > 500, "tidak ada nilai password di detail event semua kasus");
    printf("\nHASIL: %d lulus, %d gagal\n", npass, nfail);
    return nfail ? 1 : 0;
}
