/* run_mqtest.c - uji heater MQ135 sekali jalan (run=mqtest).
 * Urutan: heater ON selama mqtest_pre_s (acuan), OFF selama mqtest_off_s, ON lagi selama mqtest_on_s.
 * MQ_EN mematikan +5VD, jadi modul MQ (heater dan rangkaian keluaran) ikut mati selama OFF.
 * Setiap detik dicatat ke /SYS/MQTEST.CSV. Di akhir tiap fase dicetak ringkasan:
 * waktu keluaran turun di bawah mq_off_mv setelah OFF, dan waktu kembali di atas mq_off_mv
 * serta mencapai 90% nilai akhir setelah ON. Analisis lengkap: tools/analisis_mqtest.py */
#include "run.h"
#include "board_api.h"
#include "config.h"
#include "timekeep.h"
#include "sampler.h"
#include "button.h"
#include "led.h"
#include <stdio.h>
#include <math.h>

#define MQTEST_FILE SD_BASE "/SYS/MQTEST.CSV"

static void log_line(const char *line)
{
    sd_lock();
    FILE *f = fopen(MQTEST_FILE, "a");
    if (f) { fputs(line, f); fflush(f); fclose(f); }
    sd_unlock();
}

void run_mqtest(void)
{
    board_init();
    button_start(NULL, NULL);
    const cfg_t *c = &g_cfg;
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    bool newf = !file_exists(MQTEST_FILE);
    sd_unlock();
    if (newf) log_line("t_s,up_ms,epoch,fase,heater,mq0_mv,mq0_sd,mq0_q,mq1_mv,mq1_sd,mq1_q,v5d_mv,v5a_mv\n");
    char hdr[160];
    snprintf(hdr, sizeof(hdr), "# mqtest node=%.15s hw=%c pre=%d off=%d on=%d samples=%d off_mv=%d\n", c->node_id,
             board_hw_id(), c->mqtest_pre_s, c->mqtest_off_s, c->mqtest_on_s, c->mq_samples, c->mq_off_mv);
    log_line(hdr);
    printf("\n== UJI HEATER MQ135 ==\nON %d s (acuan), OFF %d s, ON lagi %d s. Data tiap detik ke %s\n"
           "Selama uji, MQ_EN mematikan +5VD: modul MQ ikut mati.\n",
           c->mqtest_pre_s, c->mqtest_off_s, c->mqtest_on_s, MQTEST_FILE);

    static const char *nama[3] = {"PRE", "OFF", "ON"};
    const int dur[3] = {c->mqtest_pre_s, c->mqtest_off_s, c->mqtest_on_s};
    int64_t t0 = mono_ms();
    for (int fase = 0; fase < 3; fase++) {
        if (dur[fase] == 0) continue;
        bool on = (fase != 1);
        mq_heater_set(on);
        int64_t fs = mono_ms();
        printf("[%lld s] fase %s: heater %s selama %d s\n", (long long)((fs - t0) / 1000), nama[fase], on ? "ON" : "OFF", dur[fase]);
        int64_t t_low[MAX_MQ] = {-1, -1}, t_high[MAX_MQ] = {-1, -1};
        float last[MAX_MQ] = {NAN, NAN};
        static float hist[MAX_MQ][600];          /* static: terlalu besar untuk stack task utama */
        static int64_t hist_t[600];
        int nh = 0;
        for (int s = 0; s < dur[fase]; s++) {
            int64_t loop0 = mono_ms();
            float mv[MAX_MQ] = {0}, sd[MAX_MQ] = {0};
            uint8_t q[MAX_MQ];
            for (int i = 0; i < MAX_MQ; i++) {
                q[i] = board_read_mq(i, &mv[i], &sd[i]);
                bool val = (q[i] == Q_OK || q[i] == Q_RETRY || q[i] == Q_RANGE);
                if (!val) continue;
                int64_t rel = mono_ms() - fs;
                if (!on && t_low[i] < 0 && mv[i] < c->mq_off_mv) t_low[i] = rel;
                if (on && t_high[i] < 0 && mv[i] > c->mq_off_mv) t_high[i] = rel;
                last[i] = mv[i];
            }
            if (on && nh < 600) { hist_t[nh] = mono_ms() - fs; for (int i = 0; i < MAX_MQ; i++) hist[i][nh] = mv[i]; nh++; }
            int32_t v5d = -1, v5a = -1;
            board_read_vmon(&v5d, &v5a);
            int64_t ep = 0;
            timekeep_get(&ep, NULL);
            char line[256];
            int o = snprintf(line, sizeof(line), "%.1f,%lld,%lld,%s,%d", (mono_ms() - t0) / 1000.0, (long long)mono_ms(),
                             (long long)ep, nama[fase], on ? 1 : 0);
            for (int i = 0; i < MAX_MQ; i++) {
                bool val = (q[i] == Q_OK || q[i] == Q_RETRY || q[i] == Q_RANGE);
                if (val) o += snprintf(line + o, sizeof(line) - o, ",%.1f,%.1f,%u", mv[i], sd[i], q[i]);
                else o += snprintf(line + o, sizeof(line) - o, ",,,%u", q[i]);
            }
            if (v5d >= 0) o += snprintf(line + o, sizeof(line) - o, ",%ld,%ld\n", (long)v5d, (long)v5a);
            else o += snprintf(line + o, sizeof(line) - o, ",,\n");
            log_line(line);
            if (s % 10 == 0)
                printf("  %s %3d s  mq0 %7.1f mV  mq1 %7.1f mV\n", nama[fase], s, mv[0], mv[1]);
            int64_t el = mono_ms() - loop0;
            if (el < 1000) vTaskDelay(pdMS_TO_TICKS(1000 - el));
        }
        /* ringkasan fase */
        for (int i = 0; i < MAX_MQ; i++) {
            if (fase == 1) {
                if (t_low[i] >= 0) printf("  mq%d: turun di bawah %d mV setelah %.1f s OFF\n", i, c->mq_off_mv, t_low[i] / 1000.0);
                else printf("  mq%d: TIDAK turun di bawah %d mV selama OFF (akhir %.1f mV). Cek apakah MQ_EN memutus +5VD\n",
                            i, c->mq_off_mv, last[i]);
            } else {
                int64_t t90 = -1;
                if (!isnan(last[i]) && nh > 0) {
                    float target = 0.9f * last[i];
                    for (int k = 0; k < nh; k++) if (hist[i][k] >= target) { t90 = hist_t[k]; break; }
                }
                printf("  mq%d: akhir fase %.1f mV", i, last[i]);
                if (t_high[i] >= 0) printf(", di atas %d mV setelah %.1f s", c->mq_off_mv, t_high[i] / 1000.0);
                else printf(", TIDAK pernah di atas %d mV", c->mq_off_mv);
                if (t90 >= 0) printf(", 90%% nilai akhir setelah %.1f s", t90 / 1000.0);
                printf("\n");
            }
        }
    }
    mq_heater_set(false);
    printf("UJI SELESAI. Heater dimatikan. Data: %s. Analisis: python tools/analisis_mqtest.py MQTEST.CSV\n", MQTEST_FILE);
    for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
}
