/* Uji host R0 (unsupported_field) dan R1 (queue_full) untuk core/actuate.c v1.0.5.
 * actuate.c di-include langsung supaya fungsi static (handle, on_cmd) bisa dipanggil.
 * Yang dibuktikan: logika parsing, urutan pemeriksaan, isi ack, dan "satu ack per id".
 * Yang TIDAK dibuktikan: perilaku task FreeRTOS, esp-mqtt, RMT, servo. */
#include "actuate.c"
#include <assert.h>

cfg_t g_cfg;
/* ---- jam ---- */
static int64_t s_ep = 0;
bool timekeep_get(int64_t *ep, uint8_t *src) { if (ep) *ep = s_ep; if (src) *src = 3; return true; }
/* ---- MQTT: tangkap semua ack ---- */
#define MAXA 128
static char s_pub[MAXA][ACK_JSON_MAX + 8]; static int s_npub;
static char s_enq[MAXA][ACK_JSON_MAX + 8]; static int s_nenq;
static mqtt_cmd_cb_t s_cb;
int mqtt_link_publish(const char *leaf, const char *p, int q, bool r, int w) { (void)leaf; (void)q; (void)r; (void)w; snprintf(s_pub[s_npub++], sizeof(s_pub[0]), "%s", p); return 0; }
int mqtt_link_enqueue(const char *leaf, const char *p, int q, bool r) { (void)leaf; (void)q; (void)r; snprintf(s_enq[s_nenq++], sizeof(s_enq[0]), "%s", p); return 1; }
void mqtt_link_set_cmd_cb(mqtt_cmd_cb_t cb) { s_cb = cb; }
/* ---- lain-lain ---- */
static int s_ir_sent, s_ev_irsent;
void health_raise(hcode_t c, const char *f, ...) { (void)c; (void)f; }
void health_clear(hcode_t c) { (void)c; }
bool health_active(hcode_t c) { (void)c; return false; }
void events_emit(lvl_t l, const char *code, const char *st, const char *d, const char *x) { (void)l; (void)st; (void)d; (void)x; if (!strcmp(code, "IR_SENT")) s_ev_irsent++; }
void supervisor_status_now(void) {}
void sup_register(hb_t hb, int to) { (void)hb; (void)to; }
void sup_beat(hb_t hb) { (void)hb; }
void sampler_get_latest(sampler_latest_t *o) { memset(o, 0, sizeof(*o)); }
float sampler_read_room_median(int *n) { *n = 0; return NAN; }
uint8_t board_read_grille(int n, float *t, float *rh) { (void)n; (void)t; (void)rh; return Q_NOCFG; }
bool board_adapter_present(void) { return true; }
esp_err_t irraw_init(void) { return ESP_OK; }
esp_err_t irraw_load(const char *p, int32_t *d, int max, int *n, uint32_t *c) { (void)p; (void)max; d[0] = 500; *n = 1; *c = 38000; return ESP_OK; }
esp_err_t irraw_send(const int32_t *d, int n, uint32_t c) { (void)d; (void)n; (void)c; s_ir_sent++; return ESP_OK; }
esp_err_t servo_init(void) { return ESP_OK; }
esp_err_t servo_aim(int us) { (void)us; return ESP_OK; }
void servo_release(void) {}
int servo_last_us(void) { return -1; }
int config_ac_aim_us(int i) { return g_cfg.ac[i].aim_us; }
bool file_exists(const char *p) { return strstr(p, "PANASONIC/OFF") == NULL; }

static void reset_caps(void) { s_npub = s_nenq = 0; s_ir_sent = s_ev_irsent = 0; }
static void cmd(const char *ac, const char *json)
{
    char t[96]; snprintf(t, sizeof(t), "bems/room1/ac/%s/cmd", ac);
    raw_cmd_t rc; memset(&rc, 0, sizeof(rc));
    snprintf(rc.topic, sizeof(rc.topic), "%s", t); snprintf(rc.data, sizeof(rc.data), "%s", json);
    handle(&rc);
}
static cJSON *last_ack(void) { assert(s_npub > 0); cJSON *j = cJSON_Parse(s_pub[s_npub - 1]); assert(j && "ack bukan JSON sah"); return j; }
static const char *gs(cJSON *j, const char *k) { cJSON *x = cJSON_GetObjectItemCaseSensitive(j, k); return cJSON_IsString(x) ? x->valuestring : NULL; }
static int npass, nfail;
#define CHECK(c, msg) do { if (c) { npass++; } else { nfail++; printf("GAGAL: %s (%s:%d)\n", msg, __FILE__, __LINE__); } } while (0)

static void expect_ack(const char *label, const char *state, const char *reason, const char *field, int ir)
{
    cJSON *j = last_ack();
    const char *s = gs(j, "state"), *r = gs(j, "reason"), *f = gs(j, "field");
    bool ok = s && !strcmp(s, state) && ((reason == NULL && r == NULL) || (reason && r && !strcmp(r, reason))) &&
              ((field == NULL && f == NULL) || (field && f && !strcmp(f, field))) && s_ir_sent == ir;
    printf("%-46s -> %s\n", label, s_pub[s_npub - 1]);
    CHECK(ok, label);
    cJSON_Delete(j);
}

int main(void)
{

    memset(&g_cfg, 0, sizeof(g_cfg));
    strcpy(g_cfg.node_id, "N01"); strcpy(g_cfg.room_id, "room1"); strcpy(g_cfg.topic_prefix, "bems");
    g_cfg.ac_count = 3; g_cfg.servo = true; g_cfg.servo_settle_ms = 600;
    const char *ids[3] = {"AC1", "AC2", "AC4"}, *libs[3] = {"PANASONIC", "PANASONIC", "DAIKIN"};
    int aims[3] = {2028, 2450, 550};
    for (int i = 0; i < 3; i++) { strcpy(g_cfg.ac[i].id, ids[i]); strcpy(g_cfg.ac[i].lib, libs[i]); g_cfg.ac[i].aim_us = aims[i]; g_cfg.ac[i].aim_set = true; g_cfg.ac[i].grille = -1; }
    g_cfg.cmd_min_gap_s = 0; g_cfg.cmd_ttl_s = 30; g_cfg.verify_delta_c = 3; g_cfg.verify_window_s = 300;
    iso8601_parse("2026-10-27T10:00:00Z", &s_ep);
    actuate_start();
    assert(s_cb == on_cmd);

    printf("== R0: field tidak didukung ==\n");
#define TS "\"ts\":\"2026-10-27T10:00:00Z\""
    reset_caps(); cmd("AC1", "{\"id\":\"r0a\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":25}");
    expect_ack("cool 25 biasa", "sent_unverified", "expect_none", NULL, 1);
    CHECK(s_ev_irsent == 1, "IR_SENT untuk cool 25 biasa");
    reset_caps(); cmd("AC1", "{\"id\":\"r0b\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":25,\"fan\":\"high\"}");
    expect_ack("cool 25 + fan", "rejected", "unsupported_field", "fan", 0);
    CHECK(s_ev_irsent == 0, "tidak ada IR_SENT untuk perintah dengan fan");
    reset_caps(); cmd("AC2", "{\"source\":\"bems\",\"id\":\"r0c\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":24}");
    expect_ack("metadata source (di depan)", "rejected", "unsupported_field", "source", 0);
    reset_caps(); cmd("AC4", "{\"id\":\"r0d\"," TS ",\"power\":\"off\",\"expect\":\"none\",\"swing_v\":\"auto\"}");
    expect_ack("off + swing_v", "rejected", "unsupported_field", "swing_v", 0);
    reset_caps(); cmd("AC4", "{\"id\":\"r0e\"," TS ",\"power\":\"off\",\"kipas\xc3\xa9\":1}");
    expect_ack("kunci non-ASCII", "rejected", "unsupported_field", "kipas??", 0);
    reset_caps(); cmd("AC4", "{\"id\":\"r0f\"," TS ",\"power\":\"off\",\"abcdefghijklmnopqrstuvwxyz0123456789\":1}");
    expect_ack("kunci 36 karakter dipotong 24", "rejected", "unsupported_field", "abcdefghijklmnopqrstuvwx", 0);
    reset_caps(); cmd("AC4", "{\"id\":\"r0g\"," TS ",\"power\":\"off\",\"a\\\"b\\\\c\":1}");
    expect_ack("kunci berisi kutip dan backslash", "rejected", "unsupported_field", "a\"b\\c", 0);
    reset_caps(); cmd("AC4", "{\"id\":\"r0h\"," TS ",\"power\":\"off\",\"\":1}");
    expect_ack("kunci kosong", "rejected", "unsupported_field", "", 0);
    reset_caps(); cmd("AC4", "{\"id\":\"bad id!\"," TS ",\"power\":\"off\",\"fan\":1}");
    expect_ack("id tidak sah + fan -> bad_id dulu", "rejected", "bad_id", NULL, 0);
    reset_caps(); cmd("AC4", "{" TS ",\"power\":\"off\",\"fan\":1}");
    expect_ack("tanpa id + fan -> bad_format", "rejected", "bad_format", NULL, 0);
    reset_caps(); cmd("AC4", "[{\"id\":\"r0i\"}]");
    expect_ack("root array -> bad_format", "rejected", "bad_format", NULL, 0);
    reset_caps(); cmd("AC4", "{\"id\":\"r0j\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":25,\"expect\":\"cool\"}");
    expect_ack("enam kunci lengkap (expect cool, tanpa grille)", "sent_unverified", "no_grille", NULL, 1);
    reset_caps(); cmd("AC4", "{\"id\":\"r0b\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":25}");
    expect_ack("id yang tadi ditolak dipakai ulang -> duplicate", "duplicate", NULL, NULL, 0);
    reset_caps(); cmd("AC4", "{\"id\":\"r0k\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":25.5}");
    expect_ack("setpoint pecahan tetap bad_format", "rejected", "bad_format", NULL, 0);
    reset_caps(); cmd("AC1", "{\"id\":\"r0l\"," TS ",\"power\":\"off\"}");
    expect_ack("Panasonic off tetap unsupported_state", "rejected", "unsupported_state", NULL, 0);

    printf("\n== R1: 12 perintah sekaligus, actuate belum sempat mengambil ==\n");
    reset_caps();
    char seen[12][8];
    for (int i = 0; i < 12; i++) {
        char js[200]; snprintf(seen[i], sizeof(seen[i]), "q%02d", i);
        snprintf(js, sizeof(js), "{\"id\":\"%s\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":%d}", seen[i], 20 + i % 5);
        char t[64]; snprintf(t, sizeof(t), "bems/room1/ac/%s/cmd", ids[i % 3]);
        s_cb(t, (int)strlen(t), js, (int)strlen(js));
    }
    printf("di antrean %u, ack queue_full lewat enqueue %d\n", (unsigned)uxQueueMessagesWaiting(s_q), s_nenq);
    CHECK(uxQueueMessagesWaiting(s_q) == ACT_QUEUE_LEN, "antrean terisi 8");
    CHECK(s_nenq == 12 - ACT_QUEUE_LEN, "4 ack queue_full");
    raw_cmd_t rc;
    while (xQueueReceive(s_q, &rc, 0) == pdTRUE) handle(&rc);
    for (int i = 0; i < 12; i++) {
        int cnt = 0;
        for (int k = 0; k < s_npub; k++) { cJSON *j = cJSON_Parse(s_pub[k]); if (!strcmp(gs(j, "id"), seen[i])) cnt++; cJSON_Delete(j); }
        for (int k = 0; k < s_nenq; k++) { cJSON *j = cJSON_Parse(s_enq[k]); assert(j); if (!strcmp(gs(j, "id"), seen[i])) { cnt++; CHECK(!strcmp(gs(j, "reason"), "queue_full"), "reason queue_full"); } cJSON_Delete(j); }
        CHECK(cnt == 1, "tepat satu ack per id");
    }
    for (int k = 0; k < s_nenq; k++) printf("  enqueue: %s\n", s_enq[k]);

    printf("\n== R1: id queue_full dipakai ulang setelah antrean kosong -> diproses (tidak duplicate) ==\n");
    reset_caps(); cmd("AC2", "{\"id\":\"q11\"," TS ",\"power\":\"on\",\"mode\":\"cool\",\"setpoint_c\":26}");
    expect_ack("q11 dikirim ulang", "sent_unverified", "expect_none", NULL, 1);

    printf("\n== R1: antrean penuh, id tidak sah / payload terlalu panjang ==\n");
    for (int i = 0; i < ACT_QUEUE_LEN; i++) { const char *js = "{\"id\":\"fill\"}"; s_cb("bems/room1/ac/AC1/cmd", 21, js, (int)strlen(js)); }
    reset_caps();
    { const char *js = "{\"id\":\"bad id\"}"; s_cb("bems/room1/ac/AC1/cmd", 21, js, (int)strlen(js)); }
    { char big[600]; memset(big, 'x', sizeof(big)); big[0] = '{'; s_cb("bems/room1/ac/AC2/cmd", 21, big, sizeof(big)); }
    { const char *js = "{\"id\":\"zz\"}"; s_cb("bems/room1/ac/AC9/cmd", 21, js, (int)strlen(js)); }
    for (int k = 0; k < s_nenq; k++) { printf("  enqueue: %s\n", s_enq[k]); cJSON *j = cJSON_Parse(s_enq[k]); CHECK(j && !strcmp(gs(j, "id"), ""), "id kosong untuk id tidak sah/payload panjang"); cJSON_Delete(j); }
    CHECK(s_nenq == 2, "AC tak dikenal di topik tidak dijawab (sama seperti handle)");
    while (xQueueReceive(s_q, &rc, 0) == pdTRUE) {}

    printf("\nHASIL: %d lulus, %d gagal\n", npass, nfail);
    return nfail ? 1 : 0;
}
