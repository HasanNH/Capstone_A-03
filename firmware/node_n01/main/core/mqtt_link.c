/* mqtt_link.c - esp-mqtt (komponen espressif/mqtt). TLS 8883 dengan SNI dari hostname. */
#include "mqtt_link.h"
#include "contract.h"
#include "config.h"
#include "supervisor.h"
#include "wifi_sta.h"
#include "mqtt_client.h"
#include "esp_crt_bundle.h"
#include "esp_tls_errors.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static const char *TAG = "mqtt";

static esp_mqtt_client_handle_t s_cli;
static volatile bool s_conn = false;
static volatile uint32_t s_conn_n = 0;
static bool s_sub_cmds = false;
static TaskHandle_t s_notify;
static mqtt_cmd_cb_t s_cmd_cb;
static char s_lwt_topic[96];
static char s_lwt_msg[64];
static char *s_ca_pem;
static volatile hcode_t s_last_err = H_COUNT;

#define ACK_RING 32
static int s_acked[ACK_RING];
static int s_ack_idx;
static SemaphoreHandle_t s_ack_mx, s_ack_sem;

static const hcode_t s_mqtt_codes[] = {H_MQTT_DNS, H_MQTT_TCP, H_MQTT_TLS, H_MQTT_AUTH};

void mqtt_link_topic(const char *leaf, char *out, size_t sz)
{
    snprintf(out, sz, TOPIC_NODE_FMT, g_cfg.topic_prefix, g_cfg.room_id, g_cfg.node_id, leaf);
}

bool mqtt_link_connected(void) { return s_conn; }
uint32_t mqtt_link_conn_count(void) { return s_conn_n; }
void mqtt_link_set_cmd_cb(mqtt_cmd_cb_t cb) { s_cmd_cb = cb; }
hcode_t mqtt_link_last_error(void) { return s_last_err; }

static void raise_conn_err(hcode_t c, const char *fmt, int v)
{
    s_last_err = c;
    for (size_t i = 0; i < sizeof(s_mqtt_codes) / sizeof(s_mqtt_codes[0]); i++)
        if (s_mqtt_codes[i] != c) health_clear(s_mqtt_codes[i]);
    if (!health_active(c)) health_raise(c, fmt, v);
}

static void on_mqtt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED: {
        s_conn = true;
        s_conn_n++;
        s_last_err = H_COUNT;
        for (size_t i = 0; i < sizeof(s_mqtt_codes) / sizeof(s_mqtt_codes[0]); i++) health_clear(s_mqtt_codes[i]);
        ESP_LOGI(TAG, "tersambung ke broker (ke-%lu)", (unsigned long)s_conn_n);
        /* Status online:true retained tepat setelah CONNACK (menimpa LWT sambungan lama, spesifikasi 6.3) */
        char *st = malloc(1400);
        if (st) {
            size_t n = supervisor_status_json(st, 1400, true);
            char topic[96];
            mqtt_link_topic(LEAF_STATUS, topic, sizeof(topic));
            esp_mqtt_client_enqueue(s_cli, topic, st, (int)n, QOS_STATUS, RETAIN_STATUS, true);
            free(st);
        }
        if (s_sub_cmds) {
            for (int i = 0; i < g_cfg.ac_count; i++) {
                char t[96];
                snprintf(t, sizeof(t), TOPIC_CMD_FMT, g_cfg.topic_prefix, g_cfg.room_id, g_cfg.ac[i].id);
                esp_mqtt_client_subscribe_single(s_cli, t, QOS_CMD);
                ESP_LOGI(TAG, "subscribe %s", t);
            }
        }
        if (s_notify) xTaskNotifyGive(s_notify);
        break;
    }
    case MQTT_EVENT_DISCONNECTED:
        if (s_conn) ESP_LOGW(TAG, "terputus dari broker");
        s_conn = false;
        break;
    case MQTT_EVENT_PUBLISHED:
        xSemaphoreTake(s_ack_mx, portMAX_DELAY);
        s_acked[s_ack_idx] = ev->msg_id;
        s_ack_idx = (s_ack_idx + 1) % ACK_RING;
        xSemaphoreGive(s_ack_mx);
        xSemaphoreGive(s_ack_sem);
        break;
    case MQTT_EVENT_DATA:
        if (s_cmd_cb && ev->topic_len > 0) s_cmd_cb(ev->topic, ev->topic_len, ev->data, ev->data_len);
        break;
    case MQTT_EVENT_ERROR:
        if (!ev->error_handle) break;
        /* F9 (v1.0.5): klien dimulai sebelum Wi-Fi punya IP dan langsung mencoba tersambung, jadi DNS/TCP gagal
         * (E-MQTT-DNS FAIL 0,1 s setelah boot). Itu bukan masalah broker; kondisi jaringan sudah dilaporkan kode
         * Wi-Fi. Error transport diabaikan selama Wi-Fi belum tersambung dengan IP. */
        if (ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT && !wifi_connected()) break;
        if (ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            esp_err_t te = ev->error_handle->esp_tls_last_esp_err;
            if (te == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME) raise_conn_err(H_MQTT_DNS, "DNS gagal (0x%x)", te);
            else if (te == ESP_ERR_ESP_TLS_FAILED_CONNECT_TO_HOST || te == ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT ||
                     te == ESP_ERR_ESP_TLS_CANNOT_CREATE_SOCKET)
                raise_conn_err(H_MQTT_TCP, "TCP 8883 gagal (0x%x)", te);
            else if (te != ESP_OK || ev->error_handle->esp_tls_cert_verify_flags)
                raise_conn_err(H_MQTT_TLS, "TLS gagal (0x%x)", te ? te : ev->error_handle->esp_tls_cert_verify_flags);
        } else if (ev->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            raise_conn_err(H_MQTT_AUTH, "CONNACK menolak, kode %d", ev->error_handle->connect_return_code);
        }
        break;
    default:
        break;
    }
}

static bool load_ca(void)
{
    if (s_ca_pem) return true;                 /* sudah dimuat: jangan alokasi ulang (Langkah 0 memulai klien berulang) */
    sd_lock();
    FILE *f = fopen(MQTT_CA_FILE, "r");
    if (!f) { sd_unlock(); return false; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0 && n < 16384) {
        s_ca_pem = malloc(n + 1);
        if (s_ca_pem) { size_t r = fread(s_ca_pem, 1, n, f); s_ca_pem[r] = 0; }
    }
    fclose(f);
    sd_unlock();
    return s_ca_pem != NULL;
}

esp_err_t mqtt_link_start(bool subscribe_cmds, TaskHandle_t notify_on_connect)
{
    if (s_cli) return ESP_OK;
    if (!g_cfg.mqtt_uri[0]) return ESP_ERR_INVALID_ARG;
    if (!s_ack_mx) { s_ack_mx = xSemaphoreCreateMutex(); s_ack_sem = xSemaphoreCreateBinary(); }
    s_sub_cmds = subscribe_cmds;
    s_notify = notify_on_connect;
    mqtt_link_topic(LEAF_STATUS, s_lwt_topic, sizeof(s_lwt_topic));
    snprintf(s_lwt_msg, sizeof(s_lwt_msg), "{\"online\":false,\"node\":\"%s\"}", g_cfg.node_id);

    esp_mqtt_client_config_t c;
    memset(&c, 0, sizeof(c));
    c.broker.address.uri = g_cfg.mqtt_uri;
    if (g_cfg.mqtt_ca == MQCA_SD && load_ca()) {
        c.broker.verification.certificate = s_ca_pem;
    } else {
        if (g_cfg.mqtt_ca == MQCA_SD) ESP_LOGW(TAG, "%s tidak ada, memakai bundle", MQTT_CA_FILE);
        c.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    }
    c.credentials.client_id = g_cfg.node_id;
    c.credentials.username = g_cfg.mqtt_user[0] ? g_cfg.mqtt_user : NULL;
    c.credentials.authentication.password = g_cfg.mqtt_pass[0] ? g_cfg.mqtt_pass : NULL;
    c.session.keepalive = MQTT_KEEPALIVE_S;
    c.session.protocol_ver = MQTT_PROTOCOL_V_3_1_1;
    c.session.last_will.topic = s_lwt_topic;
    c.session.last_will.msg = s_lwt_msg;
    c.session.last_will.msg_len = 0;
    c.session.last_will.qos = 1;
    c.session.last_will.retain = 1;
    c.network.reconnect_timeout_ms = 10000;
    c.network.timeout_ms = 10000;
    c.buffer.size = 2048;
    c.buffer.out_size = 2048;
    c.task.stack_size = 7168;
    s_cli = esp_mqtt_client_init(&c);
    if (!s_cli) return ESP_FAIL;
    esp_mqtt_client_register_event(s_cli, ESP_EVENT_ANY_ID, on_mqtt, NULL);
    return esp_mqtt_client_start(s_cli);
}

void mqtt_link_stop(void)
{
    if (!s_cli) return;
    esp_mqtt_client_stop(s_cli);
    esp_mqtt_client_destroy(s_cli);
    s_cli = NULL;
    s_conn = false;
}

int mqtt_link_publish_offline(int wait_ms)
{
    return mqtt_link_publish(LEAF_STATUS, s_lwt_msg, QOS_STATUS, true, wait_ms);
}

static bool wait_ack(int msg_id, int wait_ms)
{
    int64_t deadline = mono_ms() + wait_ms;
    for (;;) {
        bool found = false;
        xSemaphoreTake(s_ack_mx, portMAX_DELAY);
        for (int i = 0; i < ACK_RING; i++) if (s_acked[i] == msg_id) { found = true; s_acked[i] = 0; break; }
        xSemaphoreGive(s_ack_mx);
        if (found) return true;
        int64_t rem = deadline - mono_ms();
        if (rem <= 0) return false;
        xSemaphoreTake(s_ack_sem, pdMS_TO_TICKS(rem > 200 ? 200 : rem));
    }
}

/* v1.0.5 (R1): FAKTA dari sumber esp-mqtt 1.1.0: handler event berjalan di task mqtt yang memegang kunci API
 * rekursif, dan esp_mqtt_client_enqueue hanya membentuk pesan di outbox; pengiriman ke jaringan dilakukan
 * task mqtt. Jadi aman dipanggil dari handler tanpa menahan task mqtt menunggu jaringan. */
int mqtt_link_enqueue(const char *leaf, const char *payload, int qos, bool retain)
{
    if (!s_cli || !s_conn) return -1;
    char topic[96];
    mqtt_link_topic(leaf, topic, sizeof(topic));
    return esp_mqtt_client_enqueue(s_cli, topic, payload, 0, qos, retain ? 1 : 0, true);
}

int mqtt_link_publish(const char *leaf, const char *payload, int qos, bool retain, int wait_ms)
{
    if (!s_cli || !s_conn) return -1;
    char topic[96];
    mqtt_link_topic(leaf, topic, sizeof(topic));
    int id = esp_mqtt_client_publish(s_cli, topic, payload, 0, qos, retain ? 1 : 0);
    if (id < 0) return -1;
    if (wait_ms <= 0 || qos == 0) return 0;
    if (!wait_ack(id, wait_ms)) return -2;
    return 0;
}
