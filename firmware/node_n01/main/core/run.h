/* run.h - langkah yang dipilih lewat run= di CONFIG.TXT (spesifikasi 13) */
#pragma once
#include "a03.h"

void run_main(run_t mode);   /* logger, node, full */
void run_ircap(void);        /* P1 */
void run_coloc(void);        /* P2 */
void run_grille(void);       /* P3 */
void run_aim(void);          /* P4 */
void run_mqtest(void);       /* uji heater MQ135: OFF lalu ON, rekam tiap detik */
void run_diag(void);         /* uji diagnostik pilihan (diag_steps=), hasil di /SYS/DIAG.TXT */
