#!/usr/bin/env python3
"""mqtt_logger.py - salinan cadangan semua pesan node dari EMQX ke file JSONL (Langkah 2).

Butuh: pip install paho-mqtt
Koneksi: MQTT over TLS port 8883 dengan SNI (hostname deployment, bukan IP). CA sistem dipakai
kalau --cafile tidak diisi (EMQX Serverless memakai DigiCert Global Root CA).

Contoh:
  python mqtt_logger.py --host xxxx.ala.asia-southeast1.emqxsl.com --user logger --password RAHASIA --out rx.jsonl

Setiap baris file: {"rx": "<waktu terima UTC>", "topic": "...", "qos": 1, "retain": false, "payload": {...}}
"""
import argparse
import datetime as dt
import json
import signal
import ssl
import sys

try:
    import paho.mqtt.client as mqtt
except ImportError:
    print("paho-mqtt belum terpasang: pip install paho-mqtt")
    sys.exit(1)


def make_client(client_id, clean):
    try:   # paho-mqtt 2.x
        return mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2, client_id=client_id,
                           clean_session=clean, protocol=mqtt.MQTTv311)
    except AttributeError:   # paho-mqtt 1.x
        return mqtt.Client(client_id=client_id, clean_session=clean, protocol=mqtt.MQTTv311)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=8883)
    ap.add_argument("--user", required=True)
    ap.add_argument("--password", required=True)
    ap.add_argument("--cafile", help="file CA PEM (opsional)")
    ap.add_argument("--client-id", default="a03-logger")
    ap.add_argument("--topic", default="bems/+/node/+/#")
    ap.add_argument("--out", default="rx.jsonl")
    ap.add_argument("--persistent", action="store_true", help="clean session = false (broker mengantrekan saat logger mati)")
    a = ap.parse_args()

    out = open(a.out, "a", encoding="utf-8")
    n = {"msg": 0}
    c = make_client(a.client_id, not a.persistent)
    c.username_pw_set(a.user, a.password)
    c.tls_set(ca_certs=a.cafile, cert_reqs=ssl.CERT_REQUIRED, tls_version=ssl.PROTOCOL_TLS_CLIENT)

    def on_connect(client, userdata, flags, rc, *args):
        code = getattr(rc, "value", rc)
        if code == 0:
            print(f"tersambung, subscribe {a.topic}")
            client.subscribe(a.topic, qos=1)
        else:
            print(f"koneksi ditolak, kode {rc} (5 = tidak berhak: cek user/password atau SNI)")

    def on_message(client, userdata, msg):
        try:
            payload = json.loads(msg.payload.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            payload = msg.payload.decode("utf-8", "replace")
        rec = {"rx": dt.datetime.now(dt.timezone.utc).isoformat(timespec="milliseconds"), "topic": msg.topic,
               "qos": msg.qos, "retain": bool(msg.retain), "payload": payload}
        out.write(json.dumps(rec, ensure_ascii=False) + "\n")
        out.flush()
        n["msg"] += 1
        if n["msg"] % 50 == 0:
            print(f"{n['msg']} pesan")

    c.on_connect = on_connect
    c.on_message = on_message
    signal.signal(signal.SIGINT, lambda *x: (c.disconnect(), out.close(), sys.exit(0)))
    c.connect(a.host, a.port, keepalive=60)
    c.loop_forever(retry_first_connection=True)


if __name__ == "__main__":
    main()
