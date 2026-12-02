/* timekeep.h - jam internal yang dikoreksi NTP, cadangan HTTP (spesifikasi bagian 7) */
#pragma once
#include "a03.h"

#define EPOCH_MIN_VALID 1767225600LL   /* 2026-01-01T00:00:00Z: jam di bawah ini dianggap belum valid */

void     timekeep_init(void);
bool     timekeep_get(int64_t *epoch_s, uint8_t *src);   /* true kalau jam valid */
bool     timekeep_get_ms(int64_t *epoch_ms, uint8_t *src);
uint8_t  timekeep_src(void);
bool     timekeep_valid(void);
void     timekeep_network_up(void);      /* dipanggil wifi_sta setiap mendapat IP */
void     timekeep_network_down(void);
uint32_t timekeep_jump_gen(void);        /* naik setiap koreksi > 2 s */
int64_t  timekeep_last_jump_ms(void);
int64_t  timekeep_age_s(void);           /* -1 = belum pernah sinkron di boot ini */
int      timekeep_sync_count(void);
int      timekeep_ntp_sync_count(void);      /* hanya sinkron dari NTP (Langkah 0 menguji per profil) */
