/* nodeinfo.h - nomor boot, alasan reset, safe mode, data yang bertahan melewati reset software */
#pragma once
#include "a03.h"
#include "esp_system.h"

#define BOOT_FILE SD_BASE "/SYS/BOOT.TXT"

void        nodeinfo_early(void);             /* paling awal: alasan reset, memori RTC */
void        nodeinfo_boot_id(bool sd_ok);     /* setelah config dibaca (butuh node_id) */
void        nodeinfo_raise_reset_codes(void); /* setelah health, events, SD siap */
uint32_t    nodeinfo_boot(void);
esp_reset_reason_t nodeinfo_reset(void);
const char *nodeinfo_reset_str(void);
bool        nodeinfo_power_on(void);          /* true = daya benar-benar baru menyala */
bool        nodeinfo_safemode(void);
bool        nodeinfo_take_selftest_once(void);/* tombol BOOT 10 s sebelumnya */
void        nodeinfo_request_selftest_once(void);
void        nodeinfo_soft_wdt_restart(const char *task_name);   /* tidak kembali */
void        nodeinfo_heat_get(uint32_t *heat_s, bool *mq_lost, bool *valid);
void        nodeinfo_heat_set(uint32_t heat_s, bool mq_lost);
bool        nodeinfo_time_marker(void);       /* jam pernah valid sebelum reset software */
void        nodeinfo_set_time_marker(bool v);
