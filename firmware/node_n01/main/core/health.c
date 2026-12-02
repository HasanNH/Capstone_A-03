/* health.c - kode error aktif, tingkat terburuk, ringkasan untuk status dan LED */
#include "health.h"
#include "events.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

typedef struct {
    const char *str;
    lvl_t def_lvl;
    uint8_t area;
} hdef_t;

static const hdef_t s_def[H_COUNT] = {
#define X(id, str, lvl, area) { str, lvl, area },
#include "health_codes.h"
#undef X
};

typedef struct {
    bool active;
    lvl_t lvl;
    uint32_t count;
    int64_t first_ms, last_ms;
} hstate_t;

static hstate_t s_st[H_COUNT];
static SemaphoreHandle_t s_mx;

void health_init(void)
{
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
}

const char *lvl_str(lvl_t l)
{
    return l == LVL_FAIL ? "FAIL" : (l == LVL_WARN ? "WARN" : "INFO");
}

const char *health_code_str(hcode_t c) { return (c < H_COUNT) ? s_def[c].str : "E-?"; }

static void vraise(hcode_t c, lvl_t lvl, const char *fmt, va_list ap)
{
    if (c >= H_COUNT) return;
    if (!s_mx) health_init();
    char det[160] = "";
    if (fmt) vsnprintf(det, sizeof(det), fmt, ap);
    bool changed = false, relevel = false;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    hstate_t *s = &s_st[c];
    int64_t now = mono_ms();
    if (!s->active) {
        s->active = true;
        s->count++;
        if (s->count == 1) s->first_ms = now;
        changed = true;
    } else if (s->lvl != lvl) {
        relevel = true;                    /* sudah aktif, tingkatnya berubah (A4) */
    }
    s->lvl = lvl;
    s->last_ms = now;
    xSemaphoreGive(s_mx);
    if (changed) events_emit(lvl, s_def[c].str, "raised", det, NULL);
    else if (relevel) {
        char d2[200];
        snprintf(d2, sizeof(d2), "tingkat berubah ke %s%s%s", lvl_str(lvl), det[0] ? ": " : "", det);
        events_emit(lvl, s_def[c].str, "raised", d2, NULL);
    }
}

void health_raise(hcode_t c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vraise(c, (c < H_COUNT) ? s_def[c].def_lvl : LVL_WARN, fmt, ap);
    va_end(ap);
}

void health_raise_lvl(hcode_t c, lvl_t lvl, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vraise(c, lvl, fmt, ap);
    va_end(ap);
}

void health_clear(hcode_t c)
{
    if (c >= H_COUNT) return;
    if (!s_mx) health_init();
    bool changed = false;
    lvl_t lvl;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    lvl = s_st[c].lvl;
    if (s_st[c].active) { s_st[c].active = false; changed = true; }
    xSemaphoreGive(s_mx);
    if (changed) events_emit(lvl, s_def[c].str, "cleared", "", NULL);
}

void health_note(hcode_t c, const char *fmt, ...)
{
    if (c >= H_COUNT) return;
    char det[160] = "";
    va_list ap;
    va_start(ap, fmt);
    if (fmt) vsnprintf(det, sizeof(det), fmt, ap);
    va_end(ap);
    if (!s_mx) health_init();
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_st[c].count++;
    s_st[c].last_ms = mono_ms();
    xSemaphoreGive(s_mx);
    events_emit(s_def[c].def_lvl, s_def[c].str, NULL, det, NULL);
}

bool health_active(hcode_t c) { return c < H_COUNT && s_st[c].active; }
lvl_t health_level(hcode_t c) { return c < H_COUNT ? s_st[c].lvl : LVL_INFO; }
uint32_t health_count(hcode_t c) { return c < H_COUNT ? s_st[c].count : 0; }

/* Ubah tingkat kode yang sedang aktif. Sejak v1.0.4 (A4) perubahan tingkat ditulis sebagai event "raised"
 * dengan tingkat baru, supaya EVENTS.LOG dan topik event selalu sama dengan kondisi node sebenarnya. */
void health_set_level(hcode_t c, lvl_t lvl)
{
    if (c >= H_COUNT) return;
    if (!s_mx) health_init();
    bool relevel = false;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (s_st[c].active && s_st[c].lvl != lvl) { s_st[c].lvl = lvl; relevel = true; }
    xSemaphoreGive(s_mx);
    if (relevel) {
        char d[48];
        snprintf(d, sizeof(d), "tingkat berubah ke %s", lvl_str(lvl));
        events_emit(lvl, s_def[c].str, "raised", d, NULL);
    }
}

int health_worst(void)
{
    int w = 0;
    for (int i = 0; i < H_COUNT; i++) {
        if (!s_st[i].active) continue;
        if (s_st[i].lvl == LVL_FAIL) return 2;
        if (s_st[i].lvl == LVL_WARN) w = 1;
    }
    return w;
}

const char *health_worst_str(void)
{
    int w = health_worst();
    return w == 2 ? "FAIL" : (w == 1 ? "WARN" : "OK");
}

int health_fail_area(void)
{
    int area = 0;
    for (int i = 0; i < H_COUNT; i++) {
        if (s_st[i].active && s_st[i].lvl == LVL_FAIL && i != H_SYS_SAFEMODE) {
            if (area == 0 || s_def[i].area < area) area = s_def[i].area;
        }
    }
    return area;
}

size_t health_err_json(char *out, size_t sz)
{
    size_t o = 0;
    if (sz < 3) return 0;
    out[o++] = '[';
    bool first = true;
    for (int i = 0; i < H_COUNT; i++) {
        if (!s_st[i].active) continue;
        size_t need = strlen(s_def[i].str) + 4;
        if (o + need + 2 >= sz) break;
        o += snprintf(out + o, sz - o, "%s\"%s\"", first ? "" : ",", s_def[i].str);
        first = false;
    }
    out[o++] = ']';
    out[o] = 0;
    return o;
}

void health_print_active(void)
{
    printf("Kode aktif (%s):", health_worst_str());
    bool any = false;
    for (int i = 0; i < H_COUNT; i++) {
        if (s_st[i].active) { printf(" %s[%s]", s_def[i].str, lvl_str(s_st[i].lvl)); any = true; }
    }
    printf("%s\n", any ? "" : " tidak ada");
}
