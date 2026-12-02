/* Di-include paksa (-include) saat uji secret.c: /sdcard dialihkan ke folder sementara, remove/fopen bisa
 * dibuat gagal untuk menguji jalur E-CFG-SECRET-NODEL. */
#pragma once
#include <stdio.h>
FILE *test_fopen(const char *p, const char *m);
int test_remove(const char *p);
#define fopen(p, m) test_fopen(p, m)
#define remove(p) test_remove(p)
