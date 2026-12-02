/* Uji host: CONFIG.TXT kartu dibaca config.c (v1.0.4 atau v1.0.5). Mencetak cfg hash, jumlah error, dan
 * kunci penting. Dipakai untuk membuktikan cfg sama di v1.0.4 dan v1.0.5 untuk kartu yang sama. */
#include "config.h"
#include "health.h"
#include "board_api.h"
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#undef fopen
#undef remove
static char s_dir[256];
FILE *test_fopen(const char *p, const char *m) { char q[512]; if (!strncmp(p, "/sdcard", 7)) { snprintf(q, sizeof(q), "%s%s", s_dir, p + 7); p = q; } return fopen(p, m); }
int test_remove(const char *p) { return remove(p); }
void health_raise(hcode_t c, const char *fmt, ...) { char d[160]; va_list ap; va_start(ap, fmt); vsnprintf(d, sizeof(d), fmt, ap); va_end(ap); printf("  raise %d: %s\n", (int)c, d); }
bool secret_get(const char *k, char *o, size_t sz) { (void)k; (void)sz; o[0] = 0; return false; }
int board_parse_grille(const char *v)
{
    if (!strcmp(v, "none")) return -1;
    if (BOARD_HW_CHAR == 'A') { int x = atoi(v); return (x >= 4 && x <= 7) ? x : -2; }
    if (!strcmp(v, "bus1")) return 0;
    if (!strcmp(v, "bus2")) return 1;
    return -2;
}
bool board_gpio_free(int g) { return g == 2; }
int main(int argc, char **argv)
{
    snprintf(s_dir, sizeof(s_dir), "%s", argv[1]);
    config_load(true);
    printf("  hw=%s node=%s run=%s cfg=%08lx errors=%d servo=%d aim=%d/%d/%d mq_off_mv=%d\n", g_cfg.hw, g_cfg.node_id, run_name(g_cfg.run),
           (unsigned long)g_cfg.hash, g_cfg.n_errors, g_cfg.servo, g_cfg.ac[0].aim_us, g_cfg.ac[1].aim_us, g_cfg.ac[2].aim_us, g_cfg.mq_off_mv);
    return g_cfg.n_errors ? 1 : 0;
}
