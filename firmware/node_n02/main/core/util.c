/* util.c - fungsi bantu umum (CRC32, waktu, string, JSON, kunci SD) */
#include "a03.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <errno.h>
#include "esp_timer.h"

/* CRC-32 IEEE 802.3 (polinom terbalik 0xEDB88320), kompatibel zlib.crc32.
 * Dibuat sendiri supaya hasilnya pasti sama dengan alat Python di tools/. */
static uint32_t s_crc_table[256];
static bool s_crc_ready = false;

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) {
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        s_crc_table[i] = c;
    }
    s_crc_ready = true;
}

uint32_t crc32_ieee(uint32_t crc, const void *buf, size_t len)
{
    if (!s_crc_ready) crc_init();
    const uint8_t *p = (const uint8_t *)buf;
    crc = ~crc;
    while (len--) crc = s_crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

int64_t mono_us(void) { return esp_timer_get_time(); }
int64_t mono_ms(void) { return esp_timer_get_time() / 1000; }

static portMUX_TYPE s_mux64 = portMUX_INITIALIZER_UNLOCKED;
int64_t rd64(const volatile int64_t *p)
{
    taskENTER_CRITICAL(&s_mux64);
    int64_t v = *p;
    taskEXIT_CRITICAL(&s_mux64);
    return v;
}
void wr64(volatile int64_t *p, int64_t v)
{
    taskENTER_CRITICAL(&s_mux64);
    *p = v;
    taskEXIT_CRITICAL(&s_mux64);
}

void str_trim(char *s)
{
    if (!s) return;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    size_t i = 0;
    while (s[i] && isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

void str_copy(char *dst, const char *src, size_t dst_sz)
{
    if (!dst || dst_sz == 0) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = strlen(src);
    if (n >= dst_sz) n = dst_sz - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

bool str_is_ident(const char *s, size_t min_len, size_t max_len)
{
    size_t n = strlen(s);
    if (n < min_len || n > max_len) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!(isalnum((unsigned char)c) || c == '_' || c == '-')) return false;
    }
    return true;
}

/* Hari sejak 1970-01-01 dari tanggal sipil (algoritma Howard Hinnant). */
static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

int64_t timegm_utc(int year, int mon, int day, int hh, int mm, int ss)
{
    return days_from_civil(year, mon, day) * 86400LL + hh * 3600LL + mm * 60LL + ss;
}

void iso8601_utc(int64_t epoch, char *out, size_t out_sz)
{
    int64_t z = epoch / 86400;
    int64_t secs = epoch % 86400;
    if (secs < 0) { secs += 86400; z -= 1; }
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = (int)(yoe + era * 400);
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += (m <= 2);
    snprintf(out, out_sz, "%04d-%02u-%02uT%02d:%02d:%02dZ", y, m, d,
             (int)(secs / 3600), (int)((secs % 3600) / 60), (int)(secs % 60));
}

/* Membaca n digit desimal tepat (tanpa tanda), -1 kalau bukan digit */
static int digits(const char *p, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (!isdigit((unsigned char)p[i])) return -1;
        v = v * 10 + (p[i] - '0');
    }
    return v;
}

/* Menerima tepat "YYYY-MM-DDTHH:MM:SS" dengan akhiran opsional ".fff" lalu "Z", "+hh:mm", "-hh:mm",
 * atau tanpa akhiran (dianggap UTC). Bentuk lain ditolak (perintah dijawab bad_format). */
bool iso8601_parse(const char *s, int64_t *epoch)
{
    if (!s || strlen(s) < 19) return false;
    if (s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != 't') || s[13] != ':' || s[16] != ':') return false;
    int Y = digits(s, 4), M = digits(s + 5, 2), D = digits(s + 8, 2);
    int h = digits(s + 11, 2), m = digits(s + 14, 2), sec = digits(s + 17, 2);
    if (Y < 2020 || M < 1 || M > 12 || D < 1 || D > 31 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 60)
        return false;
    const char *p = s + 19;
    if (*p == '.') { p++; if (!isdigit((unsigned char)*p)) return false; while (isdigit((unsigned char)*p)) p++; }
    int off_min = 0;
    if (*p == 'Z' || *p == 'z') {
        p++;
    } else if (*p == '+' || *p == '-') {
        if (strlen(p) != 6 || p[3] != ':') return false;      /* tepat "+hh:mm", cek panjang dulu */
        int oh = digits(p + 1, 2), om = digits(p + 4, 2);
        if (oh < 0 || om < 0 || oh > 14 || om > 59) return false;
        off_min = (oh * 60 + om) * (*p == '+' ? 1 : -1);
        p += 6;
    }
    if (*p != 0) return false;
    *epoch = timegm_utc(Y, M, D, h, m, sec) - (int64_t)off_min * 60;
    return true;
}

/* "Mon, 12 Oct 2026 03:17:00 GMT" */
bool http_date_parse(const char *s, int64_t *epoch)
{
    static const char *mons[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    char wd[8] = {0}, mon[8] = {0}, tz[8] = {0};
    int d, y, h, m, sec;
    if (!s) return false;
    if (sscanf(s, "%3s, %d %3s %d %d:%d:%d %3s", wd, &d, mon, &y, &h, &m, &sec, tz) < 7) return false;
    int mi = -1;
    for (int i = 0; i < 12; i++) if (strcmp(mon, mons[i]) == 0) { mi = i + 1; break; }
    if (mi < 0 || y < 2020) return false;
    *epoch = timegm_utc(y, mi, d, h, m, sec);
    return true;
}

size_t json_escape(const char *in, char *out, size_t out_sz)
{
    size_t o = 0;
    if (!out || out_sz == 0) return 0;
    for (const char *p = in ? in : ""; *p && o + 7 < out_sz; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (c == '\r') { out[o++] = '\\'; out[o++] = 'r'; }
        else if (c == '\t') { out[o++] = '\\'; out[o++] = 't'; }
        else if (c < 0x20) { o += snprintf(out + o, out_sz - o, "\\u%04x", c); }
        else out[o++] = (char)c;
    }
    out[o] = 0;
    return o;
}

static int cmp_f(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

float median_f(const float *v, int n)
{
    if (n <= 0) return 0.0f;
    float tmp[16];
    if (n > 16) n = 16;
    memcpy(tmp, v, sizeof(float) * n);
    qsort(tmp, n, sizeof(float), cmp_f);
    return (n & 1) ? tmp[n / 2] : 0.5f * (tmp[n / 2 - 1] + tmp[n / 2]);
}

static SemaphoreHandle_t s_sd_mutex;

void sd_lock(void)
{
    if (!s_sd_mutex) s_sd_mutex = xSemaphoreCreateRecursiveMutex();
    xSemaphoreTakeRecursive(s_sd_mutex, portMAX_DELAY);
}

void sd_unlock(void)
{
    if (s_sd_mutex) xSemaphoreGiveRecursive(s_sd_mutex);
}

bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

void mkdir_p(const char *path)
{
    char tmp[96];
    str_copy(tmp, path, sizeof(tmp));
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0775);
            *p = '/';
        }
    }
    mkdir(tmp, 0775);
}

const char *tsrc_name(uint8_t t)
{
    switch (t) {
    case TSRC_KEPT: return "kept";
    case TSRC_HTTP: return "http";
    case TSRC_NTP:  return "ntp";
    default:        return "none";
    }
}
