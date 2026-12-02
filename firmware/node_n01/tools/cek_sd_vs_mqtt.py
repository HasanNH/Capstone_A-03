#!/usr/bin/env python3
"""cek_sd_vs_mqtt.py - bandingkan record di kartu SD dengan pesan data yang diterima lewat MQTT (Langkah 2).

Kriteria lulus L2 (spesifikasi 13.2): 100 % record SD ada di penerima, delay_s record live persentil 95 < 2 x interval.
Duplikat di penerima wajar (QoS 1 dan kirim ulang dari SD) dan harus dibuang backend dengan (node, boot, seq).

Contoh:  python cek_sd_vs_mqtt.py E:/DATA rx.jsonl
"""
import argparse
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from a03csv import read_folder, percentile  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder")
    ap.add_argument("rx")
    ap.add_argument("--interval", type=int, default=30)
    ap.add_argument("--show", type=int, default=20, help="tampilkan sejumlah record yang hilang")
    a = ap.parse_args()

    recs, st = read_folder(a.folder)
    sd = {(r["node"], r["boot"], r["seq"]): r for r in recs}
    rx_keys = collections.Counter()
    rx_rf = {}
    delays_live, live, replay, null_delay = [], 0, 0, 0
    with open(a.rx, encoding="utf-8") as fh:
        for line in fh:
            try:
                m = json.loads(line)
            except ValueError:
                continue
            if not m.get("topic", "").endswith("/data") or not isinstance(m.get("payload"), dict):
                continue
            p = m["payload"]
            rx_keys[(p.get("node"), p.get("boot"), p.get("seq"))] += 1
            rx_rf[(p.get("node"), p.get("boot"), p.get("seq"))] = p.get("rf") or 0
            if p.get("tx") == "live":
                live += 1
                if p.get("delay_s") is not None:
                    delays_live.append(p["delay_s"])
            else:
                replay += 1
            if p.get("delay_s") is None:
                null_delay += 1
    got = set(rx_keys)
    missing = sorted(k for k in sd if k not in got)
    extra = sorted(k for k in got if k not in sd)
    dups = sum(v - 1 for v in rx_keys.values() if v > 1)
    pct = 100.0 * (len(sd) - len(missing)) / len(sd) if sd else 0
    print(f"Record SD: {len(sd)} (CRC salah {st['crc']}), diterima unik: {len(got)}, duplikat: {dups}")
    print(f"Pesan live: {live}, replay: {replay}, delay_s null: {null_delay}")
    print(f"Record SD yang diterima: {pct:.3f} %  (hilang {len(missing)})")
    if extra:
        ram = sum(1 for k in extra if rx_rf.get(k, 0) & 0x02)
        print(f"Diterima tapi tidak ada di SD: {len(extra)}, {ram} di antaranya rf=0x02 (pernah tertahan di antrean RAM).")
        print("  Sejak v1.0.4 record antrean RAM tetap ditulis ke SD setelah terkirim. Penyebab yang masih mungkin:")
        print("  RAMQ_DROP_SENT di EVENTS.LOG (SD gagal lebih dari 64 slot), reset atau daya putus sebelum kartu kembali,")
        print("  atau data dari kartu lain. Firmware v1.0.3 ke bawah: record rf=0x02 memang tidak masuk SD (cacat A1).")
    for k in missing[:a.show]:
        r = sd[k]
        print(f"  hilang: node={k[0]} boot={k[1]} seq={k[2]} epoch={r['epoch']} file={r['_file']}")
    p95 = percentile(delays_live, 95)
    if p95 is not None:
        print(f"delay_s live: median {percentile(delays_live, 50):.1f} s, p95 {p95:.1f} s, maks {max(delays_live)} s")
    ok1 = sd and not missing
    ok2 = p95 is not None and p95 < 2 * a.interval
    print("\nVonis L2:")
    print(f"  {'PASS' if ok1 else 'FAIL'}  100 % record SD diterima")
    print(f"  {'PASS' if ok2 else 'FAIL'}  p95 delay_s live < {2 * a.interval} s")
    print("  (cek juga manual: tidak ada FAIL MQTT yang bertahan > 10 menit di EVENTS.LOG)")
    return 0 if ok1 and ok2 else 2


if __name__ == "__main__":
    sys.exit(main())
