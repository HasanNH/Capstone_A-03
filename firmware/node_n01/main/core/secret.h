/* secret.h - SECRET.TXT ke NVS (spesifikasi 6.1) */
#pragma once
#include "a03.h"

#define SECRET_FILE SD_BASE "/SECRET.TXT"

/* Impor SECRET.TXT kalau ada (v1.0.5, dua tahap): validasi semua baris dulu; kalau semua sah, tulis ke NVS,
 * baca balik, timpa nol, hapus file. Satu baris salah: tidak ada yang ditulis, file dibiarkan (E-CFG-SECRET). */
void secret_import(bool sd_ok);
/* Ambil kredensial dari NVS. Mengembalikan false kalau tidak ada. */
bool secret_get(const char *key, char *out, size_t sz);
