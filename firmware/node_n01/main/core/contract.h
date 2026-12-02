/*
 * contract.h - SEMUA nama topik dan konstanta kontrak MQTT di satu tempat (KONTRAK_MQTT_v2.md).
 * Kalau tim BEMS mengubah kontrak, yang diedit file ini dan pembentuk payload
 * (record.c untuk data, supervisor.c untuk status, net.c untuk meta, actuate.c untuk ack).
 */
#pragma once

/* bems/{room}/node/{node}/{leaf} */
#define TOPIC_NODE_FMT     "%s/%s/node/%s/%s"
#define LEAF_DATA          "data"
#define LEAF_STATUS        "status"
#define LEAF_EVENT         "event"
#define LEAF_META          "meta"
#define LEAF_ACK           "ack"
/* bems/{room}/ac/{ac}/cmd */
#define TOPIC_CMD_FMT      "%s/%s/ac/%s/cmd"

#define MQTT_KEEPALIVE_S   60
#define PUBACK_TIMEOUT_MS  10000
#define MQTT_CA_FILE       "/sdcard/CERT/CA.PEM"

/* QoS dan retain per topik (kontrak bagian 2) */
#define QOS_DATA    1
#define QOS_STATUS  1
#define QOS_EVENT   1
#define QOS_META    1
#define QOS_ACK     1
#define QOS_CMD     1
#define RETAIN_STATUS 1
#define RETAIN_META   1
