/* sdcard.h - mount kartu SD lewat SPI */
#pragma once
#include "a03.h"

esp_err_t sdcard_mount(void);
void      sdcard_unmount(void);
bool      sdcard_ok(void);
bool      sdcard_info(uint64_t *total_bytes, uint64_t *free_bytes);
void      sdcard_mark_removed(void);   /* setelah aman cabut SD: sdcard_mount() menolak sampai clear_removed */
void      sdcard_clear_removed(void);
bool      sdcard_removed(void);
