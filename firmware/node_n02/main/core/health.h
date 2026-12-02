/* health.h - pengelola kode error aktif (spesifikasi bagian 12) */
#pragma once
#include "a03.h"

typedef enum {
#define X(id, str, lvl, area) H_##id,
#include "health_codes.h"
#undef X
    H_COUNT
} hcode_t;

void        health_init(void);
/* Kode berstatus: muncul sampai di-clear. Event hanya saat berubah status. */
void        health_raise(hcode_t c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void        health_raise_lvl(hcode_t c, lvl_t lvl, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void        health_clear(hcode_t c);
/* Kejadian sekali (INFO): dicatat sebagai event, tidak tinggal aktif. */
void        health_note(hcode_t c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
bool        health_active(hcode_t c);
lvl_t       health_level(hcode_t c);         /* tingkat efektif saat ini */
void        health_set_level(hcode_t c, lvl_t lvl);  /* ubah tingkat kode aktif; perubahan dicatat sebagai event raised */
int         health_worst(void);              /* 0 OK, 1 WARN, 2 FAIL */
const char *health_worst_str(void);
int         health_fail_area(void);          /* 0 = tidak ada FAIL */
size_t      health_err_json(char *out, size_t sz);  /* ["E-..",...] */
const char *health_code_str(hcode_t c);
uint32_t    health_count(hcode_t c);         /* berapa kali pernah muncul */
void        health_print_active(void);
const char *lvl_str(lvl_t l);
