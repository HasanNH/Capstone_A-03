#!/bin/bash
# Uji host F7: potong fungsi board_adapter_present (dan pencatat sekali) langsung dari board_io.c A dan B,
# lalu jalankan dengan variasi vmon. Membuktikan logika teks kode, bukan pembacaan ADS1115.
set -e
ROOT=${1:-/home/claude/work}; OUT=${2:-/tmp}
for V in A B; do
  SRC=$ROOT/$V/main/board/board_io.c
  awk '/^static portMUX_TYPE s_adapt_mux/{p=1} p{print} p&&/^bool board_adapter_present/{f=1} f&&/^}/{exit}' $SRC > $OUT/adapt_$V.inc
  cat > $OUT/uji_adapt_$V.c <<EOT
#include "a03.h"
#include "config.h"
#include "health.h"
#include <stdarg.h>
cfg_t g_cfg;
static int s_notes; static char s_last[160];
void health_note(hcode_t c, const char *fmt, ...) { va_list ap; va_start(ap, fmt); vsnprintf(s_last, sizeof(s_last), fmt, ap); va_end(ap); if (c == H_PWR_ADAPTER_UNKNOWN) s_notes++; }
static bool s_vmon_absent = false; static int32_t s_last_v5a = -1;
#include "adapt_$V.inc"
int main(void)
{
    int bad = 0;
    g_cfg.vmon = false;
    for (int i = 0; i < 5; i++) if (!board_adapter_present()) bad++;
    printf("$V vmon=0: present=%d, note=%d [%s]\n", board_adapter_present(), s_notes, s_last);
    if (s_notes != 1) bad++;
    if ('$V' == 'A') {
        g_cfg.vmon = true; s_last_v5a = -1;
        if (!board_adapter_present()) bad++;               /* belum ada bacaan */
        s_last_v5a = 3900; if (board_adapter_present()) bad++;   /* +5VA turun: lepas */
        s_last_v5a = 5050; if (!board_adapter_present()) bad++;
        s_vmon_absent = true; if (!board_adapter_present()) bad++;
        printf("A vmon=1: 3900 mV -> lepas, 5050 mV -> ada, pembagi tidak ada -> ada. note total=%d\n", s_notes);
        if (s_notes != 1) bad++;
    }
    (void)s_vmon_absent; (void)s_last_v5a;
    printf("HASIL $V: %s\n", bad ? "GAGAL" : "LULUS");
    return bad;
}
EOT
  gcc -std=gnu11 -Wall -I $ROOT/uji_host/stub -I $ROOT/$V/main/core -I $ROOT/$V/main/board -I $OUT -o $OUT/uji_adapt_$V $OUT/uji_adapt_$V.c
  $OUT/uji_adapt_$V
done
