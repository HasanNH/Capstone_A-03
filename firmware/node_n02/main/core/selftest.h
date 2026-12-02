/* selftest.h - Langkah 0 Cek board (spesifikasi 13.1) */
#pragma once
#include "a03.h"

#define SELFTEST_FILE SD_BASE "/SYS/SELFTEST.TXT"

typedef enum { ST_PASS = 0, ST_WARN, ST_FAIL, ST_SKIP } st_res_t;

void st_line(const char *area, st_res_t r, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void st_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* baris detail tanpa status */
void run_selftest(bool once);
