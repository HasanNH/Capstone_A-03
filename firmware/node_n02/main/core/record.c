/* record.c */
#include "record.h"
#include "config.h"
#include "nodeinfo.h"
#include "board_api.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define CSV_NCOL 47

int record_csv_comment(char *buf, size_t sz)
{
    return snprintf(buf, sz, "#a03 sv=%d node=%s hw=%c boot=%lu fw=%s cfg=%08lx\n", A03_SV, g_cfg.node_id,
                    board_hw_id(), (unsigned long)nodeinfo_boot(), A03_FW_VERSION, (unsigned long)g_cfg.hash);
}

int record_csv_header(char *buf, size_t sz)
{
    return snprintf(buf, sz,
        "sv,node,room,hw,boot,seq,up_ms,lag_ms,epoch,t_src,rf,cfg,"
        "t0,h0,q0,t1,h1,q1,t2,h2,q2,t3,h3,q3,"
        "g1t,g1h,g1q,g2t,g2h,g2q,g3t,g3h,g3q,g4t,g4h,g4q,"
        "heat_s,mq0_mv,mq0_sd,mq0_q,mq1_mv,mq1_sd,mq1_q,mq_gain,"
        "v5d_mv,v5a_mv,crc\n");
}

static bool th_has_value(const th_val_t *v) { return v->q == Q_OK || v->q == Q_RETRY; }
static bool mq_has_value(const mq_val_t *v) { return v->q == Q_OK || v->q == Q_RETRY || v->q == Q_RANGE; }

static int put_th(char *b, size_t sz, const th_val_t *v)
{
    if (th_has_value(v)) return snprintf(b, sz, "%.2f,%.1f,%u,", v->t, v->rh, v->q);
    return snprintf(b, sz, ",,%u,", v->q);
}

int record_to_csv(const record_t *r, char *buf, size_t sz)
{
    int o = 0;
#define A(...) do { if (o < (int)sz) o += snprintf(buf + o, sz - o, __VA_ARGS__); } while (0)
    A("%d,%s,%s,%c,%lu,%lu,%lld,%ld,", A03_SV, g_cfg.node_id, g_cfg.room_id, board_hw_id(),
      (unsigned long)r->boot, (unsigned long)r->seq, (long long)r->up_ms, (long)r->lag_ms);
    if (r->t_src != TSRC_NONE) A("%lld,", (long long)r->epoch); else A(",");
    A("%s,%u,%08lx,", tsrc_name(r->t_src), r->rf, (unsigned long)r->cfg);
    for (int i = 0; i < MAX_TH; i++) { if (o < (int)sz) o += put_th(buf + o, sz - o, &r->th[i]); }
    for (int i = 0; i < MAX_GRILLE; i++) { if (o < (int)sz) o += put_th(buf + o, sz - o, &r->g[i]); }
    A("%lu,", (unsigned long)r->heat_s);
    for (int i = 0; i < MAX_MQ; i++) {
        if (mq_has_value(&r->mq[i])) A("%.1f,%.1f,%u,", r->mq[i].mv, r->mq[i].sd, r->mq[i].q);
        else A(",,%u,", r->mq[i].q);
    }
    A("%s,", board_mq_gain());
    if (r->v5d_mv >= 0) A("%ld,", (long)r->v5d_mv); else A(",");
    if (r->v5a_mv >= 0) A("%ld,", (long)r->v5a_mv); else A(",");
    if (o >= (int)sz - 12) return -1;
    uint32_t crc = crc32_ieee(0, buf, o);
    A("%08lx\n", (unsigned long)crc);
#undef A
    return o;
}

/* Memecah baris CSV menjadi kolom (tanpa tanda kutip, sesuai format yang ditulis sendiri) */
static int split(char *s, char **f, int max)
{
    int n = 0;
    f[n++] = s;
    for (char *p = s; *p && n < max; p++) {
        if (*p == ',') { *p = 0; f[n++] = p + 1; }
    }
    return n;
}

static void get_th(char **f, th_val_t *v)
{
    v->q = (uint8_t)atoi(f[2]);
    v->t = f[0][0] ? strtof(f[0], NULL) : 0.0f;
    v->rh = f[1][0] ? strtof(f[1], NULL) : 0.0f;
}

int record_from_csv(const char *line, record_t *r, csv_meta_t *meta)
{
    if (line[0] == '#' || !strncmp(line, "sv,", 3)) return 0;
    size_t len = strlen(line);
    while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
    if (len < 20 || len >= CSV_LINE_MAX) return -1;
    const char *last = NULL;
    for (size_t i = 0; i < len; i++) if (line[i] == ',') last = line + i;
    if (!last) return -1;
    size_t body = (size_t)(last - line) + 1;
    unsigned long crc_file = strtoul(last + 1, NULL, 16);
    if (crc32_ieee(0, line, body) != (uint32_t)crc_file) return -1;

    char tmp[CSV_LINE_MAX];
    memcpy(tmp, line, len);
    tmp[len] = 0;
    char *f[CSV_NCOL + 2];
    int n = split(tmp, f, CSV_NCOL + 1);
    if (n != CSV_NCOL) return -1;
    memset(r, 0, sizeof(*r));
    if (meta) {
        str_copy(meta->node, f[1], sizeof(meta->node));
        str_copy(meta->room, f[2], sizeof(meta->room));
        str_copy(meta->hw, f[3], sizeof(meta->hw));
    }
    r->boot = strtoul(f[4], NULL, 10);
    r->seq = strtoul(f[5], NULL, 10);
    r->up_ms = strtoll(f[6], NULL, 10);
    r->lag_ms = strtol(f[7], NULL, 10);
    r->epoch = f[8][0] ? strtoll(f[8], NULL, 10) : 0;
    r->t_src = TSRC_NONE;
    if (!strcmp(f[9], "kept")) r->t_src = TSRC_KEPT;
    else if (!strcmp(f[9], "http")) r->t_src = TSRC_HTTP;
    else if (!strcmp(f[9], "ntp")) r->t_src = TSRC_NTP;
    r->rf = (uint16_t)strtoul(f[10], NULL, 10);
    r->cfg = strtoul(f[11], NULL, 16);
    int k = 12;
    for (int i = 0; i < MAX_TH; i++, k += 3) get_th(&f[k], &r->th[i]);
    for (int i = 0; i < MAX_GRILLE; i++, k += 3) get_th(&f[k], &r->g[i]);
    r->heat_s = strtoul(f[k++], NULL, 10);
    for (int i = 0; i < MAX_MQ; i++, k += 3) {
        r->mq[i].mv = f[k][0] ? strtof(f[k], NULL) : 0.0f;
        r->mq[i].sd = f[k + 1][0] ? strtof(f[k + 1], NULL) : 0.0f;
        r->mq[i].q = (uint8_t)atoi(f[k + 2]);
    }
    k++;   /* mq_gain */
    r->v5d_mv = f[k][0] ? strtol(f[k], NULL, 10) : -1;
    r->v5a_mv = f[k + 1][0] ? strtol(f[k + 1], NULL, 10) : -1;
    return 1;
}

static int json_th(char *b, size_t sz, const char *key, int idx, const th_val_t *v)
{
    if (th_has_value(v)) return snprintf(b, sz, "{\"%s\":%d,\"t\":%.2f,\"rh\":%.1f,\"q\":%u}", key, idx, v->t, v->rh, v->q);
    return snprintf(b, sz, "{\"%s\":%d,\"t\":null,\"rh\":null,\"q\":%u}", key, idx, v->q);
}

int record_to_json(const record_t *r, const csv_meta_t *meta, int64_t delay_s, bool live, char *buf, size_t sz)
{
    int o = 0;
#define A(...) do { if (o < (int)sz) o += snprintf(buf + o, sz - o, __VA_ARGS__); } while (0)
    const char *node = meta ? meta->node : g_cfg.node_id;
    const char *room = meta ? meta->room : g_cfg.room_id;
    char hw[4];
    if (meta) str_copy(hw, meta->hw, sizeof(hw)); else { hw[0] = board_hw_id(); hw[1] = 0; }
    A("{\"sv\":%d,\"node\":\"%s\",\"room\":\"%s\",\"hw\":\"%s\",\"boot\":%lu,\"seq\":%lu,", A03_SV, node, room, hw,
      (unsigned long)r->boot, (unsigned long)r->seq);
    if (r->t_src != TSRC_NONE) {
        char iso[24];
        iso8601_utc(r->epoch, iso, sizeof(iso));
        A("\"ts\":\"%s\",", iso);
    } else {
        A("\"ts\":null,");
    }
    A("\"t_src\":\"%s\",\"up_ms\":%lld,\"lag_ms\":%ld,", tsrc_name(r->t_src), (long long)r->up_ms, (long)r->lag_ms);
    if (delay_s == DELAY_NULL) A("\"delay_s\":null,"); else A("\"delay_s\":%lld,", (long long)delay_s);
    A("\"tx\":\"%s\",\"cfg\":\"%08lx\",\"rf\":%u,\"th\":[", live ? "live" : "replay", (unsigned long)r->cfg, r->rf);
    int nth = board_th_count();
    for (int i = 0; i < nth; i++) {
        if (i) A(",");
        if (o < (int)sz) o += json_th(buf + o, sz - o, "i", i, &r->th[i]);
    }
    A("],\"grille\":[");
    bool first = true;
    /* g = posisi kolom (1..3 = ac1..ac3, 4 = grille tambahan). Label ac dan own hanya bisa dipastikan kalau
     * record dibuat dengan config yang sama dengan sekarang. Untuk record lama (cfg beda), keduanya null dan
     * backend memetakan g lewat meta dengan cfg yang sama dengan record. */
    bool same_cfg = (r->cfg == g_cfg.hash);
    for (int n = 0; n < MAX_GRILLE; n++) {
        const th_val_t *v = &r->g[n];
        if (v->q == Q_NOCFG) continue;
        char lab[16] = "null";
        bool own = n < MAX_AC;
        if (same_cfg) {
            const char *id = own ? g_cfg.ac[n].id : g_cfg.gx_ac;
            if (id[0]) snprintf(lab, sizeof(lab), "\"%s\"", id);
        }
        const char *ownv = same_cfg ? (own ? "true" : "false") : "null";
        if (!first) A(",");
        first = false;
        if (th_has_value(v)) A("{\"g\":%d,\"ac\":%s,\"t\":%.2f,\"rh\":%.1f,\"q\":%u,\"own\":%s}", n + 1, lab, v->t, v->rh, v->q, ownv);
        else A("{\"g\":%d,\"ac\":%s,\"t\":null,\"rh\":null,\"q\":%u,\"own\":%s}", n + 1, lab, v->q, ownv);
    }
    A("],\"mq\":{\"heat_s\":%lu,\"gain\":\"%s\",\"ch\":[", (unsigned long)r->heat_s, board_mq_gain());
    for (int i = 0; i < MAX_MQ; i++) {
        if (i) A(",");
        if (mq_has_value(&r->mq[i])) A("{\"i\":%d,\"mv\":%.1f,\"sd\":%.1f,\"q\":%u}", i, r->mq[i].mv, r->mq[i].sd, r->mq[i].q);
        else A("{\"i\":%d,\"mv\":null,\"sd\":null,\"q\":%u}", i, r->mq[i].q);
    }
    A("]},\"v\":");
    if (hw[0] == 'B') {
        A("null}");
    } else {
        A("{\"v5d_mv\":");
        if (r->v5d_mv >= 0) A("%ld", (long)r->v5d_mv); else A("null");
        A(",\"v5a_mv\":");
        if (r->v5a_mv >= 0) A("%ld", (long)r->v5a_mv); else A("null");
        A("}}");
    }
#undef A
    return (o < (int)sz) ? o : -1;
}
