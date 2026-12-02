/* record.h - format CSV di SD dan JSON topik data (spesifikasi 10, kontrak 4.1) */
#pragma once
#include "a03.h"

#define CSV_LINE_MAX  600
#define JSON_DATA_MAX 1100
#define DELAY_NULL    INT64_MIN

typedef struct {
    char node[16];
    char room[16];
    char hw[4];
} csv_meta_t;

int  record_csv_comment(char *buf, size_t sz);
int  record_csv_header(char *buf, size_t sz);
int  record_to_csv(const record_t *r, char *buf, size_t sz);
/* 1 = record valid, 0 = baris komentar/header (lewati), -1 = rusak atau CRC salah */
int  record_from_csv(const char *line, record_t *r, csv_meta_t *meta);
int  record_to_json(const record_t *r, const csv_meta_t *meta, int64_t delay_s, bool live, char *buf, size_t sz);
