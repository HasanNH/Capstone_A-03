#!/usr/bin/env python3
"""uji_v105.py - uji penerimaan perintah firmware v1.0.5 lewat EMQX (R0 dan R1).

Butuh: pip install paho-mqtt. Memakai fungsi koneksi dari kirim_perintah.py (folder yang sama).

R0, field tidak didukung (IR TIDAK boleh terpancar):
  python uji_v105.py --host HOST --user capstone --password RAHASIA --acs AC1 r0
  Lulus: kedua perintah dijawab rejected unsupported_field (field "fan" dan "source"),
         dan tidak ada event IR_SENT untuk id itu.

R1, banyak perintah sekaligus (IR AKAN terpancar sekali ke tiap AC di --acs):
  python uji_v105.py --host HOST --user capstone --password RAHASIA --acs AC1,AC2,AC4 r1 --n 12 --setpoint 25
  Lulus: setiap id mendapat tepat satu ack (sent yang disusul confirmed/not_confirmed dihitung satu).
  Jawaban yang wajar: sent_unverified untuk perintah pertama tiap AC, too_soon untuk sisanya,
  dan queue_full kalau antrean node (8) penuh.
"""
import argparse
import collections
import json
import sys
import threading
import time

import kirim_perintah as kp

EVENTS = []
EV_LOCK = threading.Lock()
FOLLOW_UP = {"confirmed", "not_confirmed"}


def subscribe_events(c, a):
    topic = f"{a.prefix}/{a.room}/node/+/event"

    def on_ev(client, userdata, msg):
        try:
            p = json.loads(msg.payload.decode())
        except ValueError:
            return
        with EV_LOCK:
            EVENTS.append(p)

    c.message_callback_add(topic, on_ev)
    c.subscribe(topic, qos=1)


def publish(c, a, ac, cmd):
    topic = f"{a.prefix}/{a.room}/ac/{ac}/cmd"
    c.publish(topic, json.dumps(cmd), qos=1)
    print(f"-> {topic} {json.dumps(cmd)}")


def acks_of(cid):
    with kp.LOCK:
        return [p for s, r, p in kp.ACKS.get(cid, [])]


def uji_r0(c, a):
    ac = a.acs[0]
    hasil = []
    for extra in ({"fan": "high"}, {"source": "bems"}):
        cid = kp.new_id("r0")
        cmd = {"id": cid, "ts": kp.now_iso(), "power": "on", "mode": "cool", "setpoint_c": a.setpoint}
        cmd.update(extra)
        publish(c, a, ac, cmd)
        w, got = kp.wait_states(cid, ["rejected:unsupported_field"], 15)
        time.sleep(3)                                  # beri waktu event IR_SENT kalau (salah) terpancar
        field = next((p.get("field") for p in acks_of(cid) if p.get("reason") == "unsupported_field"), None)
        with EV_LOCK:
            ir = [e for e in EVENTS if e.get("code") == "IR_SENT" and cid in (e.get("detail") or "")]
        ok = w is not None and field == list(extra)[0] and not ir
        hasil.append(ok)
        print(f"   => {'PASS' if ok else 'FAIL'}: ack {got}, field={field!r}, IR_SENT={len(ir)}\n")
    return all(hasil)


def uji_r1(c, a):
    print(f"PERHATIAN: perintah cool {a.setpoint} akan terpancar sekali ke tiap AC: {', '.join(a.acs)}")
    input("Tekan Enter untuk lanjut...")
    ids = []
    t0 = time.time()
    for i in range(a.n):
        ac = a.acs[i % len(a.acs)]
        cid = kp.new_id(f"r1{i:02d}")
        publish(c, a, ac, {"id": cid, "ts": kp.now_iso(), "power": "on", "mode": "cool", "setpoint_c": a.setpoint})
        ids.append(cid)
        time.sleep(max(0.0, 1.0 / a.n - 0.002))
    print(f"{a.n} perintah dikirim dalam {time.time() - t0:.2f} s, menunggu ack sampai {a.wait} s...")
    deadline = time.time() + a.wait
    while time.time() < deadline:
        if all(acks_of(cid) for cid in ids):
            time.sleep(3)                              # tunggu ack ganda yang (salah) mungkin menyusul
            break
        time.sleep(0.5)
    reasons = collections.Counter()
    ok = True
    for cid in ids:
        acks = [p for p in acks_of(cid) if p.get("state") not in FOLLOW_UP]
        for p in acks:
            reasons[f"{p.get('state')}:{p.get('reason')}" if p.get("reason") else p.get("state")] += 1
        if len(acks) != 1:
            ok = False
            print(f"   FAIL {cid}: {len(acks)} ack {[p.get('state') for p in acks]}")
    print(f"Rekap jawaban: {dict(reasons)}")
    print(f"   => {'PASS' if ok else 'FAIL'}: setiap id mendapat tepat satu ack")
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=8883)
    ap.add_argument("--user", required=True)
    ap.add_argument("--password", required=True)
    ap.add_argument("--cafile")
    ap.add_argument("--client-id", default="a03-alat-uji-v105")
    ap.add_argument("--prefix", default="bems")
    ap.add_argument("--room", default="room1")
    ap.add_argument("--acs", default="AC1", help="daftar AC milik SATU node, dipisah koma")
    ap.add_argument("--setpoint", type=int, default=25)
    ap.add_argument("--n", type=int, default=12, help="r1: jumlah perintah dalam satu detik")
    ap.add_argument("--wait", type=int, default=60, help="r1: batas tunggu ack (detik)")
    ap.add_argument("uji", choices=["r0", "r1"])
    a = ap.parse_args()
    a.acs = [x.strip() for x in a.acs.split(",") if x.strip()]
    c = kp.connect(a)
    subscribe_events(c, a)
    time.sleep(1)
    ok = uji_r0(c, a) if a.uji == "r0" else uji_r1(c, a)
    c.loop_stop()
    return 0 if ok else 2


if __name__ == "__main__":
    sys.exit(main())
