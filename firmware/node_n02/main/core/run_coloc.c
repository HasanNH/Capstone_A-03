/* run_coloc.c - P2 Co-location SHT31. Semua SHT31 diikat di satu titik, catat tiap 10 s.
 * 15 menit pertama = stabilisasi. Lulus: rata-rata selisih tiap sensor terhadap median <= 0,4 C dan <= 4 %RH (ASUMSI). */
#include "run.h"
#include "board_api.h"
#include "config.h"
#include "health.h"
#include "timekeep.h"
#include "wifi_sta.h"
#include "button.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

#define COLOC_FILE SD_BASE "/SYS/COLOC.CSV"
#define NS 8   /* 0..3 ruangan, 4..7 grille */

void run_coloc(void)
{
    board_init();
    button_start(NULL, NULL);
    if (config_wifi_enabled()) wifi_start(true);
    double sum_dt[NS] = {0}, sum_dh[NS] = {0}, max_dt[NS] = {0};
    int cnt[NS] = {0};
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    bool newf = !file_exists(COLOC_FILE);
    FILE *f = fopen(COLOC_FILE, "a");
    if (f && newf) fputs("up_ms,epoch,t_src,med_t,med_rh,t0,h0,q0,t1,h1,q1,t2,h2,q2,t3,h3,q3,g1t,g1h,g1q,g2t,g2h,g2q,g3t,g3h,g3q,g4t,g4h,g4q\n", f);
    if (f) fclose(f);
    sd_unlock();
    printf("\n== P2 CO-LOCATION ==\nCatat tiap 10 s ke %s. 15 menit pertama stabilisasi, lulus dinilai setelah 75 menit.\n", COLOC_FILE);
    int64_t t_start = mono_ms(), t_print = 0;
    for (;;) {
        int64_t loop0 = mono_ms();
        th_val_t v[NS];
        for (int i = 0; i < NS; i++) {
            v[i].q = Q_NOCFG;
            if (i < 4) { if (i < board_th_count() && board_th_configured(i)) v[i].q = board_read_th(i, &v[i].t, &v[i].rh); }
            else if (board_grille_configured(i - 4)) v[i].q = board_read_grille(i - 4, &v[i].t, &v[i].rh);
        }
        float ts[NS], hs[NS];
        int n = 0;
        for (int i = 0; i < NS; i++) if (v[i].q == Q_OK || v[i].q == Q_RETRY) { ts[n] = v[i].t; hs[n] = v[i].rh; n++; }
        float mt = n ? median_f(ts, n) : NAN, mh = n ? median_f(hs, n) : NAN;
        int64_t ep = 0;
        uint8_t src = TSRC_NONE;
        timekeep_get(&ep, &src);
        char line[400];
        int o = snprintf(line, sizeof(line), "%lld,%lld,%s,%.3f,%.2f", (long long)mono_ms(), (long long)ep, tsrc_name(src), mt, mh);
        for (int i = 0; i < NS && o < (int)sizeof(line) - 30; i++) {
            if (v[i].q == Q_OK || v[i].q == Q_RETRY) o += snprintf(line + o, sizeof(line) - o, ",%.3f,%.2f,%u", v[i].t, v[i].rh, v[i].q);
            else o += snprintf(line + o, sizeof(line) - o, ",,,%u", v[i].q);
        }
        snprintf(line + o, sizeof(line) - o, "\n");
        sd_lock();
        f = fopen(COLOC_FILE, "a");
        if (f) { fputs(line, f); fflush(f); fsync(fileno(f)); fclose(f); }
        sd_unlock();
        bool stable = mono_ms() - t_start > 15 * 60000;
        if (stable && n >= 2) {
            for (int i = 0; i < NS; i++) {
                if (!(v[i].q == Q_OK || v[i].q == Q_RETRY)) continue;
                double dt = v[i].t - mt, dh = v[i].rh - mh;
                sum_dt[i] += dt; sum_dh[i] += dh; cnt[i]++;
                if (fabs(dt) > max_dt[i]) max_dt[i] = fabs(dt);
            }
        }
        if (mono_ms() - t_print > 300000) {
            t_print = mono_ms();
            int mins = (int)((mono_ms() - t_start) / 60000);
            printf("[%d menit] median %.2f C %.1f %%RH, %d sensor%s\n", mins, mt, mh, n, stable ? "" : " (stabilisasi)");
            bool judge = mins >= 75;
            char bad[48] = "";
            for (int i = 0; i < NS; i++) {
                if (!cnt[i]) continue;
                double mdt = sum_dt[i] / cnt[i], mdh = sum_dh[i] / cnt[i];
                bool ok = fabs(mdt) <= 0.4 && fabs(mdh) <= 4.0;
                printf("  %s%d  n=%d  offset %+.3f C  %+.2f %%RH  maks|dT| %.3f  %s\n", i < 4 ? "t" : "g", i < 4 ? i : i - 3, cnt[i],
                       mdt, mdh, max_dt[i], judge ? (ok ? "OK" : "MENYIMPANG") : "");
                if (judge && !ok) { char l[6]; snprintf(l, sizeof(l), " %s%d", i < 4 ? "t" : "g", i < 4 ? i : i - 3); strncat(bad, l, sizeof(bad) - strlen(bad) - 1); }
            }
            if (judge) {
                if (bad[0]) health_raise(H_SHT_SPREAD, "%s", bad);
                else health_clear(H_SHT_SPREAD);
                printf("  P2 %s. Analisis lengkap: python tools/analisis_coloc.py COLOC.CSV\n", bad[0] ? "BELUM LULUS" : "LULUS");
            }
        }
        int64_t el = mono_ms() - loop0;
        vTaskDelay(pdMS_TO_TICKS(el < 10000 ? 10000 - el : 10));
    }
}
