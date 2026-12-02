#!/usr/bin/env python3
"""analisis_mqtest.py - ringkasan uji heater MQ135 (run=mqtest, /SYS/MQTEST.CSV).

Urutan uji di node: PRE (heater ON, acuan) -> OFF -> ON. Per kanal dihitung:
  acuan PRE      rata-rata 30 s terakhir fase PRE (mV di pin ADC)
  turun          detik sejak OFF sampai keluaran < off_mv (bukti MQ_EN memutus +5VD)
  naik           detik sejak ON sampai keluaran > off_mv
  t90            detik sejak ON sampai mencapai 90 % nilai akhir (rata-rata 60 s terakhir fase ON)
  akhir ON       rata-rata 60 s terakhir fase ON, dan selisihnya terhadap acuan PRE
Catatan: nilai di pin ADC, belum dikonversi ke Rs/R0 atau ppm (itu tugas backend).
Kalau --plot dan matplotlib terpasang, grafik disimpan ke file PNG di sebelah CSV.

Contoh:  python analisis_mqtest.py MQTEST.CSV --off-mv 50 --plot
"""
import argparse
import csv
import os
import statistics
import sys


def read(path):
    rows, off_mv, header = [], None, None
    with open(path, encoding="utf-8") as fh:
        lines = []
        for l in fh:
            if l.startswith("t_s,"):
                header = l
                continue
            if l.startswith("#"):
                for part in l.split():
                    if part.startswith("off_mv="):
                        off_mv = int(part.split("=")[1])
                lines = []         # ambil hanya uji terakhir di file
                continue
            lines.append(l)
    if header is None:
        return [], off_mv
    for r in csv.DictReader([header] + lines):
        if r.get("t_s") in (None, "", "t_s"):
            continue
        rows.append(r)
    return rows, off_mv


def series(rows, ch, fase):
    out = []
    for r in rows:
        if r["fase"] != fase or r[f"mq{ch}_mv"] == "":
            continue
        out.append((float(r["t_s"]), float(r[f"mq{ch}_mv"])))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("csv")
    ap.add_argument("--off-mv", type=int, default=None, help="ambang modul tak bertegangan (default dari header file, atau 50)")
    ap.add_argument("--plot", action="store_true")
    a = ap.parse_args()
    rows, hdr_off = read(a.csv)
    if not rows:
        print("tidak ada data")
        return 1
    off_mv = a.off_mv if a.off_mv is not None else (hdr_off if hdr_off is not None else 50)
    fase_start = {}
    for r in rows:
        fase_start.setdefault(r["fase"], float(r["t_s"]))
    print(f"Baris: {len(rows)}, ambang off_mv: {off_mv} mV, fase: " +
          ", ".join(f"{k} mulai {v:.0f} s" for k, v in fase_start.items()))
    print("\nkanal  acuan PRE   turun(OFF)   naik(ON)   t90(ON)   akhir ON   selisih vs PRE")
    for ch in (0, 1):
        pre, off, on = series(rows, ch, "PRE"), series(rows, ch, "OFF"), series(rows, ch, "ON")
        base = statistics.mean(v for _, v in pre[-30:]) if pre else None
        t_drop = next((t - fase_start["OFF"] for t, v in off if v < off_mv), None) if off else None
        t_up = next((t - fase_start["ON"] for t, v in on if v > off_mv), None) if on else None
        final = statistics.mean(v for _, v in on[-60:]) if on else None
        t90 = next((t - fase_start["ON"] for t, v in on if final is not None and v >= 0.9 * final), None) if on else None
        f = lambda x, u="": "-" if x is None else f"{x:.1f}{u}"
        diff = None if (base is None or final is None) else final - base
        print(f"mq{ch}    {f(base,' mV'):>10}  {f(t_drop,' s'):>10}  {f(t_up,' s'):>9}  {f(t90,' s'):>8}  "
              f"{f(final,' mV'):>9}  {f(diff,' mV'):>10}")
        if off and t_drop is None:
            print(f"       PERINGATAN mq{ch}: tidak turun di bawah {off_mv} mV saat OFF. Cek apakah MQ_EN benar-benar memutus +5VD.")
    print("\nCatatan: fase ON yang pendek (< beberapa jam) belum cukup untuk stabil; proposal memakai pemanasan 24 jam.")
    if a.plot:
        try:
            import matplotlib
            matplotlib.use("Agg")
            import matplotlib.pyplot as plt
        except ImportError:
            print("matplotlib tidak terpasang: pip install matplotlib")
            return 0
        fig, ax = plt.subplots(figsize=(9, 4))
        for ch in (0, 1):
            pts = [(float(r["t_s"]), float(r[f"mq{ch}_mv"])) for r in rows if r[f"mq{ch}_mv"] != ""]
            ax.plot([p[0] for p in pts], [p[1] for p in pts], label=f"mq{ch}")
        for k, v in fase_start.items():
            ax.axvline(v, color="gray", lw=0.8, ls="--")
            ax.text(v, ax.get_ylim()[1], f" {k}", va="top", fontsize=8)
        ax.axhline(off_mv, color="red", lw=0.8, ls=":")
        ax.set_xlabel("waktu sejak mulai uji (s)")
        ax.set_ylabel("tegangan di pin ADC (mV)")
        ax.legend()
        out = os.path.splitext(a.csv)[0] + ".png"
        fig.tight_layout()
        fig.savefig(out, dpi=120)
        print(f"grafik: {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
