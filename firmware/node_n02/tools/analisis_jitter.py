#!/usr/bin/env python3
"""analisis_jitter.py - jitter sampling dari lag_ms di CSV, opsional dibandingkan dengan logic analyzer.

lag_ms = selisih waktu mulai baca sebenarnya terhadap jadwal slot (dicatat node sendiri).
Varian A bisa mengeluarkan pulsa di pin penanda (mark=1, GP2): tepi naik = awal slot, lebar = lama satu siklus baca.
Ekspor logic analyzer sebagai CSV dengan kolom waktu tepi naik (detik), satu per baris (format umum PulseView/Saleae).

Contoh:  python analisis_jitter.py E:/DATA --la tepi.csv --interval 30
"""
import argparse
import csv
import os
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from a03csv import read_folder, percentile  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder")
    ap.add_argument("--la", help="CSV waktu tepi naik dari logic analyzer")
    ap.add_argument("--interval", type=int, default=30)
    a = ap.parse_args()
    recs, st = read_folder(a.folder)
    if not recs:
        print("tidak ada record")
        return 1
    lags = [r["lag_ms"] for r in recs]
    print(f"Record: {len(recs)}")
    print(f"lag_ms: min {min(lags)}, median {percentile(lags, 50):.1f}, p95 {percentile(lags, 95):.1f}, p99 {percentile(lags, 99):.1f}, maks {max(lags)}")
    by_boot = {}
    for r in recs:
        by_boot.setdefault((r["node"], r["boot"]), []).append(r)
    dif = []
    for k, R in by_boot.items():
        R.sort(key=lambda r: r["seq"])
        for i in range(len(R) - 1):
            if R[i + 1]["seq"] == R[i]["seq"] + 1:
                dif.append(R[i + 1]["up_ms"] - R[i]["up_ms"])
    if dif:
        print(f"Selisih up_ms antar record berurutan: rata-rata {statistics.mean(dif):.1f} ms, sd {statistics.pstdev(dif):.1f} ms "
              f"(nominal {a.interval * 1000} ms)")
    if a.la:
        t = []
        for row in csv.reader(open(a.la, encoding="utf-8")):
            try:
                t.append(float(row[0]))
            except (ValueError, IndexError):
                continue
        d = [(t[i + 1] - t[i]) * 1000 for i in range(len(t) - 1)]
        if d:
            err = [x - a.interval * 1000 for x in d]
            print(f"Logic analyzer: {len(d)} interval, rata-rata {statistics.mean(d):.2f} ms, sd {statistics.pstdev(d):.2f} ms, "
                  f"simpangan maks {max(abs(e) for e in err):.2f} ms dari nominal")
    return 0


if __name__ == "__main__":
    sys.exit(main())
