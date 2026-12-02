/* datalog.c - SD sebagai sumber kebenaran. Setiap baris di-fsync. */
#include "datalog.h"
#include "sdcard.h"
#include "health.h"
#include "events.h"
#include "config.h"
#include "nodeinfo.h"
#include "timekeep.h"
#include "supervisor.h"
#include "led.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <unistd.h>

static const char *TAG = "store";

typedef struct {
    char     name[14];
    uint32_t off;
    uint32_t boot;
} fentry_t;

static QueueHandle_t s_q;
static TaskHandle_t s_task, s_notify;
static SemaphoreHandle_t s_mx;            /* melindungi antrean RAM dan cache FILES */
static fentry_t *s_files = NULL;
static int s_nfiles = 0, s_cap = 0;
static volatile uint32_t s_mount_gen = 0;
static record_t s_ramq[RAMQ_LEN];
static uint32_t s_ramq_id[RAMQ_LEN];
static uint32_t s_ramq_next_id = 1;
static int s_rhead = 0, s_rcount = 0;
static record_t s_latest;
static volatile uint32_t s_latest_gen = 0;
static volatile bool s_sd_ok = false;
static volatile bool s_remove_req = false;
/* Aman cabut SD: tunggu kartu dicabut, lalu tunggu dipasang lagi (tanpa perlu RST) */
typedef enum { RM_NONE = 0, RM_WAIT_OUT, RM_WAIT_IN } rm_state_t;
static rm_state_t s_rm = RM_NONE;
#define RM_POLL_MS        5000
#define RM_NOT_PULLED_MS  300000     /* kartu tidak dicabut dalam 5 menit: dipakai lagi */
static volatile uint32_t s_seq_w = 0;
static FILE *s_fp = NULL;
static char s_open_name[14] = "";

bool datalog_sd_ok(void) { return s_sd_ok; }
uint32_t datalog_mount_gen(void) { return s_mount_gen; }
uint32_t datalog_seq_written(void) { return s_seq_w; }
void datalog_set_notify(TaskHandle_t t) { s_notify = t; }
void datalog_safe_remove(void) { s_remove_req = true; if (s_task) xTaskNotifyGive(s_task); }

/* ---------- cache FILES.TXT ---------- */
static void files_add_cache(const char *name, uint32_t off, uint32_t boot)
{
    if (s_nfiles == s_cap) {
        int ncap = s_cap ? s_cap * 2 : 64;
        fentry_t *n = realloc(s_files, ncap * sizeof(fentry_t));
        if (!n) { ESP_LOGE(TAG, "cache FILES penuh"); return; }
        s_files = n;
        s_cap = ncap;
    }
    str_copy(s_files[s_nfiles].name, name, sizeof(s_files[0].name));
    s_files[s_nfiles].off = off;
    s_files[s_nfiles].boot = boot;
    s_nfiles++;
}

static void files_load(void)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_nfiles = 0;
    sd_lock();
    FILE *f = fopen(FILES_TXT, "r");
    if (f) {
        char line[96];
        while (fgets(line, sizeof(line), f)) {
            char name[16] = "";
            unsigned long off = 0, boot = 0;
            if (sscanf(line, "%15[^,],%lu,%lu", name, &off, &boot) == 3) files_add_cache(name, off, boot);
        }
        fclose(f);
    }
    sd_unlock();
    s_mount_gen++;
    xSemaphoreGive(s_mx);
}

static bool files_append(const char *name, uint32_t off)
{
    int64_t ep = 0;
    timekeep_get(&ep, NULL);
    sd_lock();
    FILE *f = fopen(FILES_TXT, "a");
    bool ok = false;
    if (f) {
        ok = fprintf(f, "%s,%lu,%lu,%lld\n", name, (unsigned long)off, (unsigned long)nodeinfo_boot(), (long long)ep) > 0;
        fflush(f);
        if (fsync(fileno(f)) != 0) ok = false;
        fclose(f);
    }
    sd_unlock();
    if (ok) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        files_add_cache(name, off, nodeinfo_boot());
        xSemaphoreGive(s_mx);
    }
    return ok;
}

/* ---------- antrean RAM ----------
 * v1.0.4 (perbaikan A1): Net hanya MENANDAI entri yang sudah di-PUBACK (s_ramq_sent), tidak menghapusnya.
 * Yang menghapus hanya storage, setelah entri tertulis ke SD (ramq_flush), atau saat antrean penuh.
 * Sebelumnya Net menghapus entri setelah PUBACK, sehingga record itu tidak pernah masuk SD. */
static bool s_ramq_sent[RAMQ_LEN];

static void ramq_push(const record_t *r)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (s_rcount == RAMQ_LEN) {
        record_t *old = &s_ramq[s_rhead];
        bool sent = s_ramq_sent[s_rhead];
        char det[64];
        snprintf(det, sizeof(det), "boot=%lu seq=%lu", (unsigned long)old->boot, (unsigned long)old->seq);
        s_rhead = (s_rhead + 1) % RAMQ_LEN;
        s_rcount--;
        xSemaphoreGive(s_mx);
        if (sent) {
            /* Sudah sampai broker, hanya salinan SD-nya yang tidak ada */
            events_emit(LVL_WARN, "RAMQ_DROP_SENT", NULL, det, NULL);
        } else {
            events_emit(LVL_FAIL, "REC_LOST", NULL, det, NULL);
            health_raise(H_SD_RAMQ_DROP, "%s", det);
        }
        xSemaphoreTake(s_mx, portMAX_DELAY);
    }
    int idx = (s_rhead + s_rcount) % RAMQ_LEN;
    s_ramq[idx] = *r;
    s_ramq[idx].rf |= RF_SD_FAIL;          /* tanda: record sempat tertahan di RAM karena SD tidak bisa ditulis */
    s_ramq_id[idx] = s_ramq_next_id++;
    s_ramq_sent[idx] = false;
    if (s_ramq_next_id == 0) s_ramq_next_id = 1;
    s_rcount++;
    xSemaphoreGive(s_mx);
}

int datalog_ramq_count(void) { return s_rcount; }

int datalog_ramq_unsent(void)
{
    int n = 0;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    for (int k = 0; k < s_rcount; k++) if (!s_ramq_sent[(s_rhead + k) % RAMQ_LEN]) n++;
    xSemaphoreGive(s_mx);
    return n;
}

/* Entri tertua yang belum terkirim (untuk Net) */
bool datalog_ramq_next_unsent(record_t *r, uint32_t *id)
{
    bool ok = false;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    for (int k = 0; k < s_rcount && !ok; k++) {
        int idx = (s_rhead + k) % RAMQ_LEN;
        if (!s_ramq_sent[idx]) { *r = s_ramq[idx]; *id = s_ramq_id[idx]; ok = true; }
    }
    xSemaphoreGive(s_mx);
    return ok;
}

void datalog_ramq_mark_sent(uint32_t id)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    for (int k = 0; k < s_rcount; k++) {
        int idx = (s_rhead + k) % RAMQ_LEN;
        if (s_ramq_id[idx] == id) { s_ramq_sent[idx] = true; break; }
    }
    xSemaphoreGive(s_mx);
}

/* Untuk storage: entri tertua, apa pun status kirimnya */
static bool ramq_peek(record_t *r, uint32_t *id)
{
    bool ok = false;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (s_rcount > 0) { *r = s_ramq[s_rhead]; *id = s_ramq_id[s_rhead]; ok = true; }
    xSemaphoreGive(s_mx);
    return ok;
}

static void ramq_pop(uint32_t id)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (s_rcount > 0 && s_ramq_id[s_rhead] == id) { s_rhead = (s_rhead + 1) % RAMQ_LEN; s_rcount--; }
    xSemaphoreGive(s_mx);
}

bool datalog_latest(record_t *r, uint32_t *gen)
{
    if (!s_mx || s_latest_gen == 0) return false;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    *r = s_latest;
    *gen = s_latest_gen;
    xSemaphoreGive(s_mx);
    return true;
}

/* ---------- file data ---------- */
static void file_name_for(const record_t *r, char *out, size_t sz)
{
    if (r->t_src != TSRC_NONE && r->epoch > EPOCH_MIN_VALID) {
        char iso[24];
        iso8601_utc(r->epoch, iso, sizeof(iso));       /* tanggal UTC */
        snprintf(out, sz, "%.4s%.2s%.2s.CSV", iso, iso + 5, iso + 8);
    } else {
        snprintf(out, sz, "B%04lu.CSV", (unsigned long)(nodeinfo_boot() % 10000));
    }
}

static void close_file(void)
{
    if (s_fp) {
        sd_lock();
        fclose(s_fp);
        sd_unlock();
    }
    s_fp = NULL;
    s_open_name[0] = 0;
}

static bool open_file(const char *name)
{
    char path[64];
    snprintf(path, sizeof(path), DATA_DIR "/%s", name);
    sd_lock();
    mkdir_p(DATA_DIR);
    FILE *f = fopen(path, "a+");
    if (!f) { sd_unlock(); return false; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    bool repaired = false;
    if (size > 0) {
        fseek(f, size - 1, SEEK_SET);
        int c = fgetc(f);
        fseek(f, 0, SEEK_END);
        if (c != '\n') { fputc('\n', f); repaired = true; size++; }
    }
    long data_off = size;
    if (size == 0) {
        char buf[256];
        record_csv_comment(buf, sizeof(buf));
        fputs(buf, f);
        record_csv_header(buf, sizeof(buf));
        fputs(buf, f);
    }
    fflush(f);
    bool ok = fsync(fileno(f)) == 0;
    sd_unlock();
    if (!ok) { fclose(f); return false; }
    if (repaired) health_note(H_SD_TAIL_REPAIRED, "%s", name);
    s_fp = f;
    str_copy(s_open_name, name, sizeof(s_open_name));
    if (!files_append(name, (uint32_t)data_off)) return false;
    ESP_LOGI(TAG, "menulis %s mulai offset %ld", name, data_off);
    return true;
}

static void sd_failed(const char *why)
{
    events_sd_enable(false);               /* jangan mencoba menulis log ke kartu yang baru saja gagal */
    close_file();
    sdcard_unmount();
    s_sd_ok = false;
    health_raise(H_SD_WRITE, "%s", why);
}

/* Kartu kembali (mount ulang setelah gagal, atau dipasang lagi setelah aman cabut) */
static void sd_back(const char *why)
{
    s_sd_ok = true;
    events_sd_enable(true);
    files_load();
    health_clear(H_SD_MOUNT);
    health_clear(H_SD_WRITE);
    health_clear(H_SD_RAMQ_DROP);
    events_emit(LVL_INFO, "SD_BACK", NULL, why, NULL);
}

static bool write_record(const record_t *r)
{
    char name[14];
    file_name_for(r, name, sizeof(name));
    if (!s_fp || strcmp(name, s_open_name) != 0) {
        close_file();
        if (!open_file(name)) { sd_failed("buka file gagal"); return false; }
    }
    char line[CSV_LINE_MAX];
    int n = record_to_csv(r, line, sizeof(line));
    if (n <= 0) return false;
    sd_lock();
    bool ok = fwrite(line, 1, n, s_fp) == (size_t)n;
    if (ok) ok = fflush(s_fp) == 0;
    if (ok) ok = fsync(fileno(s_fp)) == 0;
    sd_unlock();
    if (!ok) { sd_failed("tulis atau fsync gagal"); return false; }
    if (r->boot == nodeinfo_boot() && r->seq > s_seq_w) s_seq_w = r->seq;
    return true;
}

/* Tulis isi antrean RAM ke SD, tertua dulu. Dipanggil sebelum record baru supaya urutan di file tetap. */
static void ramq_flush(void)
{
    int n = 0;
    record_t r;
    uint32_t id;
    while (s_sd_ok && ramq_peek(&r, &id)) {
        if (!write_record(&r)) break;          /* SD gagal lagi: sisanya tetap di RAM */
        ramq_pop(id);
        n++;
        sup_beat(HB_STORAGE);
    }
    if (n) {
        char det[48];
        snprintf(det, sizeof(det), "%d record dari RAM ditulis ke SD", n);
        events_emit(LVL_INFO, "RAMQ_FLUSH", NULL, det, NULL);
    }
}

/* Aman cabut: periksa kartu tiap 5 s dengan mencoba mount (hanya membaca). */
static void removal_poll(int64_t now, int64_t rm_since)
{
    sdcard_clear_removed();
    bool present = sdcard_mount() == ESP_OK;
    if (s_rm == RM_WAIT_OUT) {
        if (!present) {
            s_rm = RM_WAIT_IN;
            ESP_LOGW(TAG, "kartu sudah dicabut. Pasang lagi, node melanjutkan sendiri.");
        } else if (now - rm_since > RM_NOT_PULLED_MS) {
            s_rm = RM_NONE;                       /* tidak jadi dicabut: pakai lagi */
            led_set_sd_safe(false);
            sd_back("tidak dicabut dalam 5 menit, dipakai lagi");
            return;
        } else {
            sdcard_unmount();                     /* kartu masih di slot: lepas lagi sampai dicabut */
        }
        sdcard_mark_removed();
        return;
    }
    if (!present) { sdcard_mark_removed(); return; }   /* RM_WAIT_IN: belum dipasang */
    s_rm = RM_NONE;
    led_set_sd_safe(false);
    sd_back("kartu dipasang lagi");
}

static void check_space(void)
{
    uint64_t total = 0, freeb = 0;
    if (!sdcard_info(&total, &freeb) || total == 0) return;
    if (freeb * 100 < total * 5) {
        if (!health_active(H_SD_LOW_SPACE)) health_raise(H_SD_LOW_SPACE, "kosong %llu MB", (unsigned long long)(freeb >> 20));
    } else {
        health_clear(H_SD_LOW_SPACE);
    }
}

static void storage_task(void *arg)
{
    int64_t last_mount_try = mono_ms();
    int64_t last_space = 0;
    int64_t last_rm_poll = 0, rm_since = 0;
    sup_register(HB_STORAGE, 90);
    for (;;) {
        record_t r;
        bool got = xQueueReceive(s_q, &r, pdMS_TO_TICKS(RM_POLL_MS)) == pdTRUE;
        sup_beat(HB_STORAGE);
        int64_t now = mono_ms();

        if (s_remove_req) {
            s_remove_req = false;
            events_sd_enable(false);
            close_file();
            sdcard_unmount();
            sdcard_mark_removed();
            s_sd_ok = false;
            s_rm = RM_WAIT_OUT;
            rm_since = last_rm_poll = now;
            led_set_sd_safe(true);
            ESP_LOGW(TAG, "SD aman dicabut. Cabut kartunya, salin data, pasang lagi: node melanjutkan sendiri. "
                          "Selama itu record ditahan di RAM (maks %d).", RAMQ_LEN);
        }
        if (s_rm != RM_NONE) {
            if (now - last_rm_poll >= RM_POLL_MS) { last_rm_poll = now; removal_poll(now, rm_since); }
        } else if (!s_sd_ok && now - last_mount_try >= 30000) {
            last_mount_try = now;
            sdcard_clear_removed();
            if (sdcard_mount() == ESP_OK) {
                sd_back("mount ulang berhasil");
            } else if (!health_active(H_SD_MOUNT) && !health_active(H_SD_WRITE)) {
                health_raise(H_SD_MOUNT, "mount ulang gagal");
            }
        }
        if (s_sd_ok && s_rcount > 0) ramq_flush();
        if (got) {
            bool stored = false;
            if (s_sd_ok) stored = write_record(&r);
            if (!stored) ramq_push(&r);
            else {
                xSemaphoreTake(s_mx, portMAX_DELAY);
                s_latest = r;
                s_latest_gen++;
                if (s_latest_gen == 0) s_latest_gen = 1;
                xSemaphoreGive(s_mx);
            }
            if (s_notify) xTaskNotifyGive(s_notify);
        }
        if (s_sd_ok && now - last_space > 600000) {
            last_space = now;
            check_space();
        }
    }
}

esp_err_t datalog_start(TaskHandle_t notify_task)
{
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
    s_notify = notify_task;
    s_q = xQueueCreate(SAMPLER_QUEUE_LEN, sizeof(record_t));
    if (!s_q) return ESP_ERR_NO_MEM;
    s_sd_ok = sdcard_ok();
    if (s_sd_ok) files_load();
    else health_raise(H_SD_MOUNT, "SD tidak ter-mount saat boot");
    xTaskCreate(storage_task, "storage", 6144, NULL, 6, &s_task);
    return ESP_OK;
}

bool datalog_submit(const record_t *r)
{
    if (!s_q) return false;
    return xQueueSend(s_q, r, 0) == pdTRUE;
}

/* ---------- pointer kirim ---------- */
static bool ptr_read(const char *path, dl_ptr_t *p)
{
    bool ok = false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[80];
    if (fgets(line, sizeof(line), f)) {
        int e = 0;
        long off = 0;
        unsigned long gen = 0, crc = 0;
        char name[14] = "";
        if (sscanf(line, "%d,%ld,%lu,%13[^,],%lx", &e, &off, &gen, name, &crc) == 5) {
            char body[64];
            int n = snprintf(body, sizeof(body), "%d,%ld,%lu,%s", e, off, gen, name);
            if (crc32_ieee(0, body, n) == (uint32_t)crc && e >= 0 && off >= 0) {
                p->entry = e;
                p->offset = off;
                p->gen = (uint32_t)gen;
                str_copy(p->name, name, sizeof(p->name));
                ok = true;
            }
        }
    }
    fclose(f);
    return ok;
}

void datalog_ptr_load(dl_ptr_t *p)
{
    dl_ptr_t a = {0}, b = {0};
    sd_lock();
    bool va = ptr_read(PTR_TXT, &a);
    bool vb = ptr_read(PTR_BAK, &b);
    bool any = file_exists(PTR_TXT) || file_exists(PTR_BAK);
    sd_unlock();
    uint32_t keep_gen = (a.gen > b.gen) ? a.gen : b.gen;
    if (va && (!vb || a.gen >= b.gen)) *p = a;
    else if (vb) *p = b;
    else {
        memset(p, 0, sizeof(*p));
        if (any) health_note(H_SD_PTR_RESET, "PTR.TXT dan PTR.BAK rusak, kirim ulang dari awal");
    }
    if (va || vb) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        bool match = p->entry < s_nfiles && !strcmp(s_files[p->entry].name, p->name);
        xSemaphoreGive(s_mx);
        if (!match) {
            health_note(H_SD_PTR_RESET, "entri %d %s tidak ada di FILES.TXT, kirim ulang dari awal", p->entry, p->name);
            memset(p, 0, sizeof(*p));
            p->gen = keep_gen;     /* generasi tetap naik supaya file pointer lama kalah */
        }
    }
    ESP_LOGI(TAG, "pointer: entri %d (%s) offset %ld gen %lu", p->entry, p->name, p->offset, (unsigned long)p->gen);
}

void datalog_ptr_save(dl_ptr_t *p)
{
    if (!s_sd_ok) return;
    dl_ptr_t q = *p;
    q.gen = p->gen + 1;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (q.entry < s_nfiles) str_copy(q.name, s_files[q.entry].name, sizeof(q.name));
    else str_copy(q.name, "-", sizeof(q.name));
    xSemaphoreGive(s_mx);
    char body[64];
    int n = snprintf(body, sizeof(body), "%d,%ld,%lu,%s", q.entry, q.offset, (unsigned long)q.gen, q.name);
    sd_lock();
    mkdir_p(SD_BASE "/SYS");
    FILE *f = fopen((q.gen & 1) ? PTR_TXT : PTR_BAK, "w");    /* bergantian dua file */
    if (f) {
        fprintf(f, "%s,%08lx\n", body, (unsigned long)crc32_ieee(0, body, n));
        fflush(f);
        fsync(fileno(f));
        fclose(f);
    }
    sd_unlock();
    p->gen = q.gen;
    str_copy(p->name, q.name, sizeof(p->name));
}

/* Akhir rentang entri e = offset_awal entri berikutnya yang memakai file sama (file dibuka ulang) */
static long entry_end(int e)
{
    for (int j = e + 1; j < s_nfiles; j++) {
        if (!strcmp(s_files[j].name, s_files[e].name)) return (long)s_files[j].off;
    }
    return LONG_MAX;
}

int datalog_read(dl_ptr_t *p, record_t *r, csv_meta_t *m, long *next_off)
{
    if (!s_sd_ok) return 0;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (p->entry >= s_nfiles) { xSemaphoreGive(s_mx); return 0; }
    fentry_t ent = s_files[p->entry];
    long end = entry_end(p->entry);
    bool has_next = p->entry + 1 < s_nfiles;
    uint32_t next_start = has_next ? s_files[p->entry + 1].off : 0;
    xSemaphoreGive(s_mx);

    if (p->offset < (long)ent.off) p->offset = ent.off;
    if (p->offset >= end) {
        if (has_next) { p->entry++; p->offset = next_start; return 2; }
        return 0;
    }
    char path[64];
    snprintf(path, sizeof(path), DATA_DIR "/%s", ent.name);
    char line[CSV_LINE_MAX];
    sd_lock();
    FILE *f = fopen(path, "r");
    if (!f) {
        sd_unlock();
        if (has_next) { p->entry++; p->offset = next_start; return 2; }
        return 0;
    }
    fseek(f, p->offset, SEEK_SET);
    char *got = fgets(line, sizeof(line), f);
    long pos = ftell(f);
    fclose(f);
    sd_unlock();

    bool complete = got && strchr(line, '\n') != NULL;
    if (!complete || pos > end) {
        /* Akhir file, atau baris belum lengkap. Kalau ada entri yang lebih baru, sisa ini ditinggal. */
        if (has_next) { p->entry++; p->offset = next_start; return 2; }
        return 0;
    }
    *next_off = pos;
    int k = record_from_csv(line, r, m);
    if (k == 1) return 1;
    if (k == 0) return 3;
    return -1;
}
