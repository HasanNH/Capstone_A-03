/* datalog.h - task Storage (CSV + fsync), FILES.TXT, pointer kirim, antrean RAM (spesifikasi 10, 11) */
#pragma once
#include "a03.h"
#include "record.h"

#define DATA_DIR   SD_BASE "/DATA"
#define FILES_TXT  DATA_DIR "/FILES.TXT"
#define PTR_TXT    SD_BASE "/SYS/PTR.TXT"
#define PTR_BAK    SD_BASE "/SYS/PTR.BAK"

#define SAMPLER_QUEUE_LEN 20
#define RAMQ_LEN          64

typedef struct {
    int      entry;     /* indeks baris FILES.TXT */
    long     offset;    /* posisi byte di file entri itu */
    uint32_t gen;
    char     name[14];  /* nama file entri, untuk mengecek pointer masih cocok dengan FILES.TXT */
} dl_ptr_t;

esp_err_t datalog_start(TaskHandle_t notify_task);   /* notify_task boleh NULL (mode logger) */
void      datalog_set_notify(TaskHandle_t t);
bool      datalog_submit(const record_t *r);         /* dari sampler, tidak menunggu */
void      datalog_safe_remove(void);                 /* tombol BOOT 3 s */
uint32_t  datalog_seq_written(void);
bool      datalog_sd_ok(void);
uint32_t  datalog_mount_gen(void);                   /* naik setiap FILES.TXT dimuat (boot atau mount ulang) */

/* Antrean RAM saat SD gagal atau dicabut. Net mengirim dari sini lebih dulu dan hanya MENANDAI entri yang
 * sudah di-PUBACK. Storage menulis semua entri ke SD begitu kartu kembali, lalu menghapusnya. Record yang
 * terkirim dari RAM akan terkirim lagi dari SD (duplikat, dibuang backend lewat (node, boot, seq)). */
int       datalog_ramq_count(void);                    /* semua entri */
int       datalog_ramq_unsent(void);                   /* entri yang belum di-PUBACK */
bool      datalog_ramq_next_unsent(record_t *r, uint32_t *id);
void      datalog_ramq_mark_sent(uint32_t id);

/* Record terbaru yang sudah tersimpan di SD, untuk jalur live saat net masih menyusul tunggakan.
 * gen naik setiap ada record baru. */
bool      datalog_latest(record_t *r, uint32_t *gen);

/* Pembaca untuk Net. Panggil ptr_load hanya saat datalog_sd_ok(). Pointer yang tidak cocok dengan
 * FILES.TXT (kartu diganti, FILES.TXT dihapus) direset ke awal dengan catatan E-SD-PTR-RESET. */
void      datalog_ptr_load(dl_ptr_t *p);
void      datalog_ptr_save(dl_ptr_t *p);
/* Kembalian: 1 record terbaca, 0 tersusul (tidak ada baris baru), 2 pindah entri (panggil lagi),
 * 3 baris header dilewati, -1 baris rusak dilewati. *next_off = posisi setelah baris. */
int       datalog_read(dl_ptr_t *p, record_t *r, csv_meta_t *m, long *next_off);
