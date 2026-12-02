/* run_grille.c - P3 Karakterisasi grille. Catat suhu tiap grille dan median ruangan tiap 5 s.
 * AC dinyalakan dan dimatikan manual dengan remote. Analisis: tools/analisis_grille.py */
#include "run.h"
#include "board_api.h"
#include "config.h"
#include "timekeep.h"
#include "wifi_sta.h"
#include "sampler.h"
#include "button.h"
#include <stdio.h>
#include <math.h>
#include <unistd.h>

#define GRILLE_FILE SD_BASE "/SYS/GRILLE.CSV"

void run_grille(void)
{
    board_init();
    button_start(NULL, NULL);
    if (config_wifi_enabled()) wifi_start(true);
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    bool newf = !file_exists(GRILLE_FILE);
    FILE *f = fopen(GRILLE_FILE, "a");
    if (f && newf) {
        fprintf(f, "# ac1=%s ac2=%s ac3=%s g4=%s\n", g_cfg.ac[0].id, g_cfg.ac[1].id, g_cfg.ac[2].id, g_cfg.gx_ac);
        fputs("up_ms,epoch,t_src,med_t,n_room,g1t,g1q,g2t,g2q,g3t,g3q,g4t,g4q\n", f);
    }
    if (f) fclose(f);
    sd_unlock();
    printf("\n== P3 KARAKTERISASI GRILLE ==\nNyalakan dan matikan AC dengan remote minimal 5 kali, jeda sekitar 15 menit per kondisi.\n"
           "Catat jam setiap tombol ditekan. Data: %s\n", GRILLE_FILE);
    int64_t t_print = 0;
    for (;;) {
        int64_t loop0 = mono_ms();
        int nroom = 0;
        float med = sampler_read_room_median(&nroom);
        th_val_t g[MAX_GRILLE];
        for (int n = 0; n < MAX_GRILLE; n++) {
            g[n].q = Q_NOCFG;
            if (board_grille_configured(n)) g[n].q = board_read_grille(n, &g[n].t, &g[n].rh);
        }
        int64_t ep = 0;
        uint8_t src = TSRC_NONE;
        timekeep_get(&ep, &src);
        char line[256];
        int o = snprintf(line, sizeof(line), "%lld,%lld,%s,%.3f,%d", (long long)mono_ms(), (long long)ep, tsrc_name(src), med, nroom);
        for (int n = 0; n < MAX_GRILLE && o < (int)sizeof(line) - 20; n++) {
            if (g[n].q == Q_OK || g[n].q == Q_RETRY) o += snprintf(line + o, sizeof(line) - o, ",%.3f,%u", g[n].t, g[n].q);
            else o += snprintf(line + o, sizeof(line) - o, ",,%u", g[n].q);
        }
        snprintf(line + o, sizeof(line) - o, "\n");
        sd_lock();
        f = fopen(GRILLE_FILE, "a");
        if (f) { fputs(line, f); fflush(f); fsync(fileno(f)); fclose(f); }
        sd_unlock();
        if (mono_ms() - t_print > 30000) {
            t_print = mono_ms();
            printf("median ruang %.2f C (%d) |", med, nroom);
            for (int n = 0; n < MAX_GRILLE; n++)
                if (g[n].q == Q_OK || g[n].q == Q_RETRY) printf(" g%d %.2f (%+.2f)", n + 1, g[n].t, g[n].t - med);
            printf("\n");
        }
        int64_t el = mono_ms() - loop0;
        vTaskDelay(pdMS_TO_TICKS(el < 5000 ? 5000 - el : 10));
    }
}
