#!/usr/bin/env python3
"""cek_data.py - periksa data Langkah 1 (Mode 1 Logger) dari folder /DATA kartu SD.

Kriteria lulus L1 (spesifikasi 13.2, angka ASUMSI awal):
  durasi >= 24 jam, kelengkapan slot >= 99,5 %, laju gagal akhir I2C < 0,1 % per kanal,
  tidak ada reset tidak normal (lihat EVENTS.LOG), tidak ada FAIL aktif di akhir.

Satu run = satu atau beberapa boot. Tanpa --boot, vonis dihitung untuk boot dengan rentang waktu
terpanjang di tiap node (ditulis di keluaran). Dengan --boot, boot yang dipilih dianggap satu run:
jeda di antara boot itu dihitung sebagai slot hilang (memang data yang hilang selama run).

Perubahan v1.0.4 (perbaikan A6):
  - kelengkapan dan durasi per boot, bukan dari rentang seluruh kartu (jeda antar-run tidak lagi
    dihitung sebagai slot hilang);
  - --boot untuk memilih run;
  - heat_s terakhir diambil dari record dengan (boot, seq) terbesar, bukan baris terakhir file;
  - EVENTS.LOG dibaca per boot: kode aktif dihitung ulang tiap boot, event boot=0 (firmware
    sebelum v1.0.4) digabung ke boot berikutnya, tingkat terakhir yang menang.

Contoh:  python cek_data.py E:/DATA --events E:/EVENTS.LOG
         python cek_data.py E:/DATA --events E:/EVENTS.LOG --boot 57
         python cek_data.py E:/DATA --boot 57-59
"""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from a03csv import read_folder, percentile, RF, CHANNELS  # noqa: E402


def parse_boots(s):
    """'57' / '57,58' / '57-59' -> set"""
    out = set()
    for part in s.split(","):
        part = part.strip()
        if not part:
            continue
        if "-" in part:
            a, b = part.split("-", 1)
            out.update(range(int(a), int(b) + 1))
        else:
            out.add(int(part))
    return out


def guess_interval(R):
    timed = sorted({r["epoch"] for r in R if r["epoch"] is not None})
    ds = sorted({timed[i + 1] - timed[i] for i in range(len(timed) - 1) if timed[i + 1] > timed[i]})
    return ds[0] if ds else None


def boot_summary(Rb, interval):
    """Ringkasan satu boot: n, celah seq, rentang waktu, kelengkapan."""
    seqs = sorted({r["seq"] for r in Rb})
    gaps = sum(seqs[i + 1] - seqs[i] - 1 for i in range(len(seqs) - 1))
    ep = sorted({r["epoch"] for r in Rb if r["epoch"] is not None})
    s = {"n": len(Rb), "gaps": gaps, "timed": len(ep), "t0": None, "t1": None}
    if ep:
        s["t0"], s["t1"] = ep[0], ep[-1]
        s["dur_h"] = (ep[-1] - ep[0]) / 3600.0
        expected = (ep[-1] - ep[0]) // interval + 1
        s["compl"] = 100.0 * len(ep) / expected if expected else 0.0
        s["expected"] = expected
    else:
        up = [r["up_ms"] for r in Rb]
        s["dur_h"] = (max(up) - min(up)) / 3600000.0
        s["compl"] = 100.0 * len(seqs) / (len(seqs) + gaps) if seqs else 0.0
        s["expected"] = len(seqs) + gaps
    return s


def read_events(path):
    """Baris EVENTS.LOG dikelompokkan per boot. boot=0 (firmware lama) ikut boot berikutnya."""
    per_boot = collections.OrderedDict()
    pending0 = []
    bootid_reset = False
    with open(path, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            p = line.rstrip("\r\n").split(",", 6)
            if len(p) < 7 or p[0] == "boot":
                continue
            try:
                b = int(p[0])
            except ValueError:
                continue
            ev = {"boot": b, "lvl": p[4], "code": p[5], "det": p[6]}
            if ev["code"] == "E-SYS-BOOTID-RESET":
                bootid_reset = True
            if b == 0:
                pending0.append(ev)
                continue
            lst = per_boot.setdefault(b, [])
            if pending0:
                for e in pending0:
                    e["boot"] = b
                lst.extend(pending0)
                pending0 = []
            lst.append(ev)
    return per_boot, pending0, bootid_reset


def active_at_end(events):
    """Kode aktif di akhir satu boot. 'raised' (termasuk 'tingkat berubah') menimpa tingkat lama."""
    active = {}
    for e in events:
        if e["det"].startswith("raised"):
            active[e["code"]] = e["lvl"]
        elif e["det"].startswith("cleared"):
            active.pop(e["code"], None)
    return active


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder", help="folder DATA dari kartu SD")
    ap.add_argument("--interval", type=int, default=None, help="interval_s (default: ditebak dari data)")
    ap.add_argument("--events", help="EVENTS.LOG untuk menghitung reset dan FAIL aktif")
    ap.add_argument("--boot", help="boot yang dinilai sebagai satu run, misalnya 57 atau 57,58 atau 57-59")
    a = ap.parse_args()

    recs, st = read_folder(a.folder)
    print(f"File: {st['files']}, baris valid: {st['lines']}, CRC salah: {st['crc']}, rusak: {st['bad']}")
    if not recs:
        print("Tidak ada record.")
        return 1
    want = parse_boots(a.boot) if a.boot else None
    ev_boot, ev_tail0, bootid_reset = (read_events(a.events) if a.events else ({}, [], False))
    if bootid_reset:
        print("PERINGATAN: ada E-SYS-BOOTID-RESET di EVENTS.LOG. Nomor boot bisa berulang; pisahkan data per kartu/periode.")

    nodes = sorted({r["node"] for r in recs})
    print("Node:", ", ".join(nodes))
    ok_all = True
    for node in nodes:
        R_all = [r for r in recs if r["node"] == node]
        print(f"\n===== {node} (hw {R_all[0]['hw']}) =====")
        interval = a.interval or guess_interval(R_all) or 30
        boots = sorted({r["boot"] for r in R_all})
        dup = len(R_all) - len({(r["boot"], r["seq"]) for r in R_all})
        print(f"Interval: {interval} s, boot: {len(boots)} ({boots[0]} sampai {boots[-1]}), duplikat (boot,seq): {dup}")

        # Tabel per boot
        summ = {b: boot_summary([r for r in R_all if r["boot"] == b], interval) for b in boots}
        print("\nboot    record  celah_seq  berjam  durasi_jam  kelengkapan")
        for b in boots:
            s = summ[b]
            print(f"{b:5} {s['n']:8} {s['gaps']:10} {s['timed']:7} {s['dur_h']:11.2f}  {s['compl']:9.3f} %")
        # Jeda antar boot yang berurutan (kalau jam valid)
        for b0, b1 in zip(boots, boots[1:]):
            if summ[b0]["t1"] is not None and summ[b1]["t0"] is not None:
                gap = summ[b1]["t0"] - summ[b0]["t1"]
                print(f"  jeda boot {b0} ke {b1}: {gap} s ({gap / 3600.0:.2f} jam)")

        # Pilih run yang dinilai
        if want:
            run = sorted(b for b in boots if b in want)
            if not run:
                print(f"Boot {sorted(want)} tidak ada di data node ini.")
                ok_all = False
                continue
            how = "dipilih --boot"
        else:
            run = [max(boots, key=lambda b: summ[b]["dur_h"])]
            how = "boot dengan rentang terpanjang; pakai --boot untuk memilih run lain"
        R = [r for r in R_all if r["boot"] in run]
        print(f"\nDinilai: boot {run} ({how})")

        ep = sorted({r["epoch"] for r in R if r["epoch"] is not None})
        if len(run) == 1:
            s = summ[run[0]]
            dur_h, compl = s["dur_h"], s["compl"]
        elif ep:
            dur_h = (ep[-1] - ep[0]) / 3600.0
            expected = (ep[-1] - ep[0]) // interval + 1
            compl = 100.0 * len(ep) / expected if expected else 0.0
        else:
            dur_h = sum(summ[b]["dur_h"] for b in run)
            tot = sum(summ[b]["expected"] for b in run)
            compl = 100.0 * sum(summ[b]["n"] for b in run) / tot if tot else 0.0
            print("  (tanpa jam valid: jeda antar boot tidak bisa dihitung)")
        print(f"Rentang: {dur_h:.2f} jam, kelengkapan {compl:.3f} %, record berjam valid {len(ep)}/{len(R)}")

        # kualitas per kanal
        print("\nKanal   dipakai   OK     ulang   gagal_akhir  rentang   laju_gagal")
        worst = 0.0
        for ch in CHANNELS:
            used = [r[ch + "_q"] for r in R if r[ch + "_q"] != 6]
            if not used:
                continue
            c = collections.Counter(used)
            fail = c[2] + c[3] + c[4]
            rate = 100.0 * fail / len(used)
            worst = max(worst, rate)
            print(f"{ch:6} {len(used):8} {c[0]:6} {c[1]:7} {fail:11} {c[5]:8}   {rate:7.3f} %")
        flags = collections.Counter()
        for r in R:
            for bit, name in RF.items():
                if r["rf"] & bit:
                    flags[name] += 1
        print("\nBendera rf:", ", ".join(f"{k}={v}" for k, v in sorted(flags.items())) or "tidak ada")
        lags = [r["lag_ms"] for r in R]
        print(f"lag_ms: median {percentile(lags, 50):.0f}, p95 {percentile(lags, 95):.0f}, maks {max(lags)}")
        last = max(R, key=lambda r: (r["boot"], r["seq"]))
        print(f"heat_s terakhir (boot {last['boot']} seq {last['seq']}): {last['heat_s']} s, "
              f"q MQ: {last['mq0_q']}/{last['mq1_q']}")

        crit = [
            ("durasi >= 24 jam", dur_h >= 24.0, f"{dur_h:.2f} jam"),
            ("kelengkapan >= 99,5 %", compl >= 99.5, f"{compl:.3f} %"),
            ("gagal akhir I2C < 0,1 % per kanal", worst < 0.1, f"terburuk {worst:.3f} %"),
        ]
        if a.events:
            resets = collections.Counter()
            for b in run:
                for e in ev_boot.get(b, []):
                    if e["code"].startswith("E-SYS-RESET") and e["det"].startswith("raised"):
                        resets[f"{e['code']} (boot {b})"] += 1
            ends = active_at_end(ev_boot.get(run[-1], []))
            fails = sorted(c for c, l in ends.items() if l == "FAIL")
            warns = sorted(c for c, l in ends.items() if l == "WARN")
            print(f"\nEVENTS.LOG boot {run}:")
            print("  Reset tidak normal:", dict(resets) or "tidak ada")
            print(f"  Aktif di akhir boot {run[-1]}: FAIL {fails or 'tidak ada'}, WARN {warns or 'tidak ada'}")
            if run[-1] not in ev_boot:
                print(f"  PERINGATAN: tidak ada event untuk boot {run[-1]} di EVENTS.LOG (file dari kartu lain?)")
            crit.append(("tidak ada reset tidak normal", not resets, f"{sum(resets.values())} kali"))
            crit.append(("tidak ada FAIL aktif di akhir", not fails, ", ".join(fails) or "-"))
        print("\nVonis L1:")
        for name, ok, val in crit:
            print(f"  {'PASS' if ok else 'FAIL'}  {name}: {val}")
            ok_all &= ok
    if a.events and ev_tail0:
        print(f"\nCatatan: {len(ev_tail0)} event boot=0 di akhir EVENTS.LOG tanpa boot sesudahnya (tidak dinilai).")
    if not a.events:
        print("\nCatatan: tanpa --events, kriteria reset dan FAIL aktif belum dinilai.")
    if ok_all and not a.events:
        print("\nHASIL: PASS SEBAGIAN (data lulus, reset dan FAIL aktif belum dicek)")
    else:
        print(f"\nHASIL: {'PASS' if ok_all else 'BELUM LULUS'}")
    return 0 if ok_all else 2


if __name__ == "__main__":
    sys.exit(main())
