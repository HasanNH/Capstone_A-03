/* net.h - task Net: kirim dari antrean RAM lalu dari SD lewat pointer, pointer maju hanya setelah PUBACK */
#pragma once
#include "a03.h"

void     net_start(bool full_mode);
int64_t  net_backlog_s(void);      /* umur record tertua yang belum terkirim, -1 = tidak diketahui */
uint32_t net_seq_sent(void);
size_t   net_meta_json(char *buf, size_t sz);
int      ircmd_list_states(const char *lib, char *json_out, size_t sz);   /* ["OFF","COOL_25",...] */
