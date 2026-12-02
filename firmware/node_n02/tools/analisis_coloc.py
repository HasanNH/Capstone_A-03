#!/usr/bin/env python3
"""analisis_coloc.py - tabel offset SHT31 dari P2 co-location (/SYS/COLOC.CSV).

Setiap baris berisi semua sensor di satu titik. Offset sensor = rata-rata (nilai sensor - median semua sensor)
setelah masa stabilisasi. Lulus (ASUMSI, sekitar 2 x akurasi tipikal SHT31): |offset| <= 0,4 C dan <= 4 %RH.
Offset dipakai saat analisis/backend, TIDAK diterapkan di node.

Contoh:  python analisis_coloc.py COLOC.CSV --stab 15 --out offset.csv
"""
import argparse
import csv
import statistics
import sys

SENS = ["t0", "t1", "t2", "t3", "g1", "g2", "g3", "g4"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("coloc")
    ap.add_argument("--stab", type=float, default=15.0, help="menit stabilisasi yang dibuang")
    ap.add_argument("--tol-t", type=float, default=0.4)
    ap.add_argument("--tol-rh", type=float, default=4.0)
    ap.add_argument("--out", help="tulis tabel offset ke CSV")
    a = ap.parse_args()

    rows = list(csv.DictReader(open(a.coloc, encoding="utf-8")))
    if not rows:
        print("file kosong")
        return 1
    t0 = int(rows[0]["up_ms"])
    keys = {}
    for s in SENS:
        if s.startswith("t"):
            keys[s] = (s, "h" + s[1:], "q" + s[1:])
        else:
            keys[s] = (s + "t", s + "h", s + "q")
    dev = {s: {"t": [], "h": []} for s in SENS}
    used_rows = 0
    for r in rows:
        if (int(r["up_ms"]) - t0) / 60000.0 < a.stab:
            continue
        vals = {}
        for s, (kt, kh, kq) in keys.items():
            if r.get(kt, "") != "" and r.get(kq) in ("0", "1"):
                vals[s] = (float(r[kt]), float(r[kh]))
        if len(vals) < 2:
            continue
        mt = statistics.median(v[0] for v in vals.values())
        mh = statistics.median(v[1] for v in vals.values())
        used_rows += 1
        for s, (t, h) in vals.items():
            dev[s]["t"].append(t - mt)
            dev[s]["h"].append(h - mh)
    dur = (int(rows[-1]["up_ms"]) - t0) / 60000.0
    print(f"Durasi {dur:.1f} menit, baris dipakai setelah stabilisasi {a.stab:.0f} menit: {used_rows}")
    if dur < 75:
        print("PERINGATAN: kurang dari 75 menit, hasil belum boleh dipakai untuk vonis P2")
    print("\nsensor   n     offset_T   sd_T    maks|dT|  offset_RH  sd_RH   vonis")
    table, ok_all = [], True
    for s in SENS:
        d = dev[s]
        if not d["t"]:
            continue
        ot, oh = statistics.mean(d["t"]), statistics.mean(d["h"])
        st = statistics.pstdev(d["t"])
        sh = statistics.pstdev(d["h"])
        mx = max(abs(x) for x in d["t"])
        ok = abs(ot) <= a.tol_t and abs(oh) <= a.tol_rh
        ok_all &= ok
        table.append((s, len(d["t"]), ot, st, mx, oh, sh, ok))
        print(f"{s:6} {len(d['t']):5}   {ot:+.3f}   {st:.3f}   {mx:.3f}    {oh:+.2f}     {sh:.2f}   {'OK' if ok else 'MENYIMPANG'}")
    if a.out:
        with open(a.out, "w", newline="", encoding="utf-8") as fh:
            w = csv.writer(fh)
            w.writerow(["sensor", "n", "offset_t_c", "sd_t_c", "max_abs_dt_c", "offset_rh", "sd_rh", "ok"])
            for row in table:
                w.writerow([row[0], row[1], f"{row[2]:.4f}", f"{row[3]:.4f}", f"{row[4]:.4f}", f"{row[5]:.3f}", f"{row[6]:.3f}", int(row[7])])
        print(f"\noffset ditulis ke {a.out}")
    print(f"\nHASIL P2: {'LULUS' if ok_all and dur >= 75 else 'BELUM LULUS'}")
    return 0 if ok_all else 2


if __name__ == "__main__":
    sys.exit(main())
