/* sampler.h - jadwal sampling tetap, baca sensor, aturan heater MQ, buat record */
#pragma once
#include "a03.h"

typedef struct {
    bool     valid;
    float    room_median;      /* median SHT31 ruangan yang valid */
    int      room_n;
    th_val_t g[MAX_GRILLE];
    uint32_t heat_s;
    int32_t  v5d_mv, v5a_mv;
    uint32_t seq;
} sampler_latest_t;

void        sampler_start(void);
void        sampler_get_latest(sampler_latest_t *out);
const char *sampler_ac_obs(int ac_idx);     /* cold_air / no_cold_air / unclear / unknown */
void        mq_heater_set(bool on);
bool        mq_heater_on(void);
int64_t     mq_heater_on_ms(void);          /* lama heater menyala di boot ini */
/* Dipakai juga oleh Langkah 0 dan P2/P3: baca semua TH ruangan dan hitung median */
float       sampler_read_room_median(int *n_valid);
