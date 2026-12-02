#!/usr/bin/env python3
"""kirim_perintah.py - kirim perintah AC ke node lewat EMQX dan tampilkan ack (Langkah 3).

Butuh: pip install paho-mqtt

Satu perintah:
  python kirim_perintah.py --host HOST --user alat --password RAHASIA --ac AC1 --power on --setpoint 25 --expect cool
  python kirim_perintah.py ... --ac AC1 --power off --expect off
  python kirim_perintah.py ... --ac AC1 --power on --setpoint 25 --id c001 --ts-offset -120   (uji stale)

Urutan uji Langkah 3 (panduan bagian 12), AC pertama dan kedua dari node yang sama:
  python kirim_perintah.py ... --uji --ac AC1 --ac2 AC2 --setpoint 25 --sp-kosong 18

Topik perintah: {prefix}/{room}/ac/{AC}/cmd. Ack dibaca dari {prefix}/{room}/node/+/ack.
"""
import argparse
import datetime as dt
import json
import ssl
import sys
import threading
import time
import uuid

try:
    import paho.mqtt.client as mqtt
except ImportError:
    print("paho-mqtt belum terpasang: pip install paho-mqtt")
    sys.exit(1)

ACKS = {}            # id -> list of (state, reason, payload)
LOCK = threading.Lock()


def now_iso(offset_s=0):
    t = dt.datetime.now(dt.timezone.utc) + dt.timedelta(seconds=offset_s)
    return t.strftime("%Y-%m-%dT%H:%M:%SZ")


def new_id(tag="c"):
    return f"{tag}{uuid.uuid4().hex[:10]}"


def make_client(cid):
    try:
        return mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2, client_id=cid, protocol=mqtt.MQTTv311)
    except AttributeError:
        return mqtt.Client(client_id=cid, protocol=mqtt.MQTTv311)


def connect(a):
    c = make_client(a.client_id)
    c.username_pw_set(a.user, a.password)
    c.tls_set(ca_certs=a.cafile, cert_reqs=ssl.CERT_REQUIRED, tls_version=ssl.PROTOCOL_TLS_CLIENT)
    ready = threading.Event()

    def on_connect(client, userdata, flags, rc, *args):
        if getattr(rc, "value", rc) == 0:
            client.subscribe(f"{a.prefix}/{a.room}/node/+/ack", qos=1)
            ready.set()
        else:
            print(f"koneksi ditolak, kode {rc}")

    def on_message(client, userdata, msg):
        try:
            p = json.loads(msg.payload.decode())
        except ValueError:
            return
        with LOCK:
            ACKS.setdefault(p.get("id", ""), []).append((p.get("state"), p.get("reason"), p))
        extra = f" reason={p.get('reason')}" if p.get("reason") else ""
        if "dT" in p:
            extra += f" dT={p['dT']} t_ms={p.get('t_ms')}"
        if "prev" in p:
            extra += f" prev={p['prev']}"
        print(f"  ack {p.get('ac')} id={p.get('id')} state={p.get('state')}{extra} ac_state={p.get('ac_state')}")

    c.on_connect = on_connect
    c.on_message = on_message
    c.connect(a.host, a.port, keepalive=60)
    c.loop_start()
    if not ready.wait(20):
        print("gagal tersambung ke broker dalam 20 s")
        sys.exit(1)
    return c


def send(c, a, ac, power, sp=None, expect="none", cid=None, ts_offset=0):
    cid = cid or new_id()
    cmd = {"id": cid, "ts": now_iso(ts_offset), "power": power}
    if power == "on":
        cmd.update({"mode": "cool", "setpoint_c": sp})
    if expect != "none":
        cmd["expect"] = expect
    topic = f"{a.prefix}/{a.room}/ac/{ac}/cmd"
    print(f"-> {topic} {json.dumps(cmd)}")
    c.publish(topic, json.dumps(cmd), qos=1)
    return cid


def wait_states(cid, wanted, timeout):
    """Tunggu sampai salah satu state di 'wanted' muncul untuk id itu."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        with LOCK:
            got = [s for s, r, p in ACKS.get(cid, [])]
            reasons = [f"{s}:{r}" if r else s for s, r, p in ACKS.get(cid, [])]
        for w in wanted:
            if w in got or w in reasons:
                return w, reasons
        time.sleep(0.2)
    with LOCK:
        reasons = [f"{s}:{r}" if r else s for s, r, p in ACKS.get(cid, [])]
    return None, reasons


def uji(c, a):
    hasil = []
    vw = a.verify_window + 30

    def step(no, desc, cid, wanted, timeout=15):
        w, got = wait_states(cid, wanted, timeout)
        ok = w is not None
        hasil.append((no, desc, ok, got))
        print(f"   => {'PASS' if ok else 'FAIL'} (diharapkan {wanted}, diterima {got})\n")
        return ok

    input(f"Pastikan {a.ac} dan {a.ac2} MATI, lalu tekan Enter...")
    print("1) Perintah cool ke AC pertama")
    id1 = send(c, a, a.ac, "on", a.setpoint, "cool")
    t1 = time.time()
    step(1, "cool ke AC pertama -> sent", id1, ["sent"])
    print("2) Ulangi dengan id yang sama")
    send(c, a, a.ac, "on", a.setpoint, "cool", cid=id1)
    step(2, "id sama -> duplicate", id1, ["duplicate"])
    print("3) id baru, ts 2 menit lalu")
    id3 = send(c, a, a.ac, "on", a.setpoint, "cool", ts_offset=-120)
    step(3, "ts lama -> rejected stale", id3, ["rejected:stale"])
    print("4) id baru ke AC yang sama, segera")
    id4 = send(c, a, a.ac, "on", a.setpoint, "cool")
    step(4, "terlalu rapat -> rejected too_soon (atau busy kalau sudah lewat cmd_min_gap_s)", id4, ["rejected:too_soon", "busy"])
    print("5) Ke AC kedua saat verifikasi AC pertama masih berjalan")
    id5 = send(c, a, a.ac2, "on", a.setpoint, "cool")
    step(5, "AC kedua diproses -> sent (bukan busy)", id5, ["sent", "sent_unverified", "sent_unverifiable"])
    print(f"   menunggu konfirmasi AC pertama (maks {vw} s)...")
    step("1b", "AC pertama -> confirmed", id1, ["confirmed", "not_confirmed"], timeout=vw)
    hasil[-1] = ("1b", hasil[-1][1], wait_states(id1, ["confirmed"], 0.1)[0] is not None, hasil[-1][3])
    wait = max(0, a.gap + 2 - (time.time() - t1))
    if wait:
        print(f"   jeda {wait:.0f} s supaya lewat cmd_min_gap_s")
        time.sleep(wait)
    print("6) Matikan AC pertama")
    id6 = send(c, a, a.ac, "off", expect="off")
    t6 = time.time()
    step(6, "off -> sent", id6, ["sent"])
    step("6b", "off -> confirmed", id6, ["confirmed", "not_confirmed"], timeout=vw)
    hasil[-1] = ("6b", hasil[-1][1], wait_states(id6, ["confirmed"], 0.1)[0] is not None, hasil[-1][3])
    wait = max(0, a.gap + 2 - (time.time() - t6))
    if wait:
        print(f"   jeda {wait:.0f} s")
        time.sleep(wait)
    print(f"7) State yang belum direkam (cool {a.sp_kosong})")
    id7 = send(c, a, a.ac, "on", a.sp_kosong, "cool")
    step(7, "state belum direkam -> rejected unsupported_state", id7, ["rejected:unsupported_state"])
    print("RINGKASAN")
    for no, desc, ok, got in hasil:
        print(f"  {str(no):3} {'PASS' if ok else 'FAIL'}  {desc}  {got}")
    print("Cek juga manual: AC benar-benar menyala/mati sesuai status confirmed. Matikan AC kedua dengan remote.")
    return all(ok for _, _, ok, _ in hasil)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=8883)
    ap.add_argument("--user", required=True)
    ap.add_argument("--password", required=True)
    ap.add_argument("--cafile")
    ap.add_argument("--client-id", default="a03-alat-uji")
    ap.add_argument("--prefix", default="bems")
    ap.add_argument("--room", default="room1")
    ap.add_argument("--ac", default="AC1")
    ap.add_argument("--ac2", default="AC2")
    ap.add_argument("--power", choices=["on", "off"], default="on")
    ap.add_argument("--setpoint", type=int, default=25)
    ap.add_argument("--sp-kosong", type=int, default=18, help="setpoint yang sengaja belum direkam (uji 7)")
    ap.add_argument("--expect", choices=["cool", "off", "none"], default="none")
    ap.add_argument("--id")
    ap.add_argument("--ts-offset", type=int, default=0, help="geser ts perintah (detik), negatif = masa lalu")
    ap.add_argument("--wait", type=int, default=20, help="lama menunggu ack untuk satu perintah (detik)")
    ap.add_argument("--gap", type=int, default=60, help="cmd_min_gap_s di node")
    ap.add_argument("--verify-window", type=int, default=300, help="verify_window_s di node")
    ap.add_argument("--uji", action="store_true", help="jalankan urutan uji Langkah 3")
    a = ap.parse_args()
    c = connect(a)
    if a.uji:
        ok = uji(c, a)
        c.loop_stop()
        return 0 if ok else 2
    cid = send(c, a, a.ac, a.power, a.setpoint, a.expect, cid=a.id, ts_offset=a.ts_offset)
    timeout = a.verify_window + 30 if a.expect != "none" else a.wait
    print(f"menunggu ack (maks {timeout} s, Ctrl+C untuk berhenti)...")
    try:
        wait_states(cid, ["confirmed", "not_confirmed", "rejected", "duplicate", "busy", "failed",
                          "sent_unverified", "sent_unverifiable"], timeout)
    except KeyboardInterrupt:
        pass
    c.loop_stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
