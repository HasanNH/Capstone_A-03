#!/usr/bin/env python3
"""analisis_grille.py - pilih verify_delta_c dan verify_window_s dari P3 (/SYS/GRILLE.CSV).

Kejadian ON dan OFF diambil dari file catatan (disarankan) atau dideteksi otomatis.
File catatan CSV (jam UTC atau up_ms dari node): kolom  waktu,grille,aksi
  contoh:  2026-10-20T02:15:00Z,g1,on     atau    1234567,g1,off

Cara firmware memverifikasi (actuate.c, verify_tick): t0 = suhu grille saat perintah dikirim,
lalu tiap 5 s dihitung dT = t0 - t (ON) atau t - t0 (OFF). Terkonfirmasi kalau dT >= verify_delta_c
KAPAN SAJA di dalam verify_window_s. Ambang dan jendela yang sama dipakai untuk ON dan OFF.
Alat ini memakai definisi yang sama: perubahan TERBESAR dari t0 di dalam jendela W.

Aturan rekomendasi (PERTIMBANGAN ENGINEERING):
  verify_window_s = W terkecil yang membuat perubahan terkecil semua kejadian (ON dan OFF)
                    >= 2 x derau OFF dan >= 1,5 C
  verify_delta_c  = 0,5 x perubahan terkecil di W itu (margin 2x), dibatasi 0,5 sampai 10.

Perubahan v1.0.4 (perbaikan A7):
  - Sebelumnya ambang dipilih dan diuji di kejadian yang sama, sehingga "5/5 lulus" pasti terjadi
    (ambang = 0,5 x minimum). Sekarang ada uji leave-one-out: tiap kejadian diuji dengan ambang
    yang dipilih dari kejadian LAIN. Angka itu yang dipakai sebagai bukti P3.
  - Perubahan diukur sebagai maksimum di dalam jendela (sama dengan firmware), bukan nilai di ujung.
  - Kejadian OFF ikut dianalisis. Pemanasan grille setelah AC mati biasanya lebih lambat dari
    pendinginan, jadi OFF sering yang menentukan jendela.

Lulus P3: setiap kejadian lulus di uji leave-one-out (misalnya 5 dari 5 ON dan 5 dari 5 OFF).

Contoh:  python analisis_grille.py GRILLE.CSV --notes catatan.csv
"""
import argparse
import csv
import datetime as dt
import statistics
import sys

WINDOWS = [60, 120, 180, 240, 300, 420, 600]


def parse_time(s):
    s = s.strip()
    if s.isdigit():
        return ("up", int(s))
    t = dt.datetime.strptime(s.replace("Z", "+0000"), "%Y-%m-%dT%H:%M:%S%z")
    return ("ep", int(t.timestamp()))


def series(rows, g):
    """Daftar (up_ms, epoch, grille_t, median)"""
    out = []
    for r in rows:
        if r.get(g + "t", "") == "" or r.get("med_t", "") in ("", "nan"):
            continue
        try:
            out.append((int(r["up_ms"]), int(r["epoch"] or 0), float(r[g + "t"]), float(r["med_t"])))
        except ValueError:
            continue
    return out


def value_at(s, up_ms):
    best = None
    for p in s:
        if p[0] >= up_ms:
            return p
        best = p
    return best


def max_change(s, t_on, w, kind):
    """Perubahan terbesar dari t0 dalam (t_on, t_on + w]. ON: turun, OFF: naik."""
    p0 = value_at(s, t_on)
    best = 0.0
    for p in s:
        if p[0] <= t_on:
            continue
        if p[0] > t_on + w * 1000:
            break
        d = (p0[2] - p[2]) if kind == "on" else (p[2] - p0[2])
        best = max(best, d)
    return best


def auto_events(s):
    """Deteksi dari selisih d = median - grille.
    ON : d naik melewati 1,5 C setelah sebelumnya < 0,75 C, waktu dimundurkan ke saat d masih <= 0,3 C.
    OFF: d turun di bawah 0,75 C setelah sebelumnya > 1,5 C, waktu dimundurkan ke puncak d terakhir."""
    ev, state = [], None
    for i, p in enumerate(s):
        d = p[3] - p[2]
        if state != "on" and d > 1.5:
            j = i
            while j > 0 and (s[j][3] - s[j][2]) > 0.3 and p[0] - s[j][0] < 300000:
                j -= 1
            ev.append(("on", s[j][0]))
            state = "on"
        elif state == "on" and d < 0.75:
            k0 = i
            while k0 > 0 and p[0] - s[k0 - 1][0] < 600000:
                k0 -= 1
            peak = max(range(k0, i + 1), key=lambda k: s[k][3] - s[k][2])
            dpk = s[peak][3] - s[peak][2]
            j = peak
            while j < i and (s[j + 1][3] - s[j + 1][2]) >= dpk - 0.3:
                j += 1
            ev.append(("off", s[j][0]))
            state = "off"
    return ev


def choose(changes, noise):
    """changes: daftar dict {W: perubahan}. Kembalikan (W, delta, min) atau None."""
    for w in WINDOWS:
        mn = min(c[w] for c in changes)
        if mn >= max(1.5, 2 * noise):
            return w, max(0.5, min(10.0, round(0.5 * mn, 1))), mn
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("grille")
    ap.add_argument("--notes")
    a = ap.parse_args()
    rows = [r for r in csv.DictReader(l for l in open(a.grille, encoding="utf-8") if not l.startswith("#"))]
    notes = []
    if a.notes:
        for r in csv.reader(open(a.notes, encoding="utf-8")):
            if len(r) >= 3 and not r[0].startswith("#") and r[0].strip().lower() != "waktu":
                notes.append((parse_time(r[0]), r[1].strip(), r[2].strip().lower()))
    rc = 0
    for g in ("g1", "g2", "g3", "g4"):
        s = series(rows, g)
        if len(s) < 20:
            continue
        print(f"\n===== {g} ({len(s)} titik) =====")
        if notes:
            evs = []
            for (kind, v), gg, act in notes:
                if gg != g or act not in ("on", "off"):
                    continue
                if kind == "up":
                    evs.append((act, v))
                else:
                    near = min(s, key=lambda p: abs(p[1] - v))
                    evs.append((act, near[0]))
        else:
            evs = auto_events(s)
            print("(kejadian dideteksi otomatis; lebih baik pakai --notes)")
        if not evs:
            print("tidak ada kejadian")
            continue
        changes = []
        for kind, t in evs:
            c = {w: max_change(s, t, w, kind) for w in WINDOWS}
            changes.append(c)
            print(f"  {kind.upper():3} up_ms={t}: perubahan maks (C) " + " ".join(f"{w}s={c[w]:4.1f}" for w in WINDOWS))
        n_on = sum(1 for k, _ in evs if k == "on")
        n_off = len(evs) - n_on
        if n_off == 0:
            print("  PERINGATAN: tidak ada kejadian OFF. Firmware memakai ambang yang sama untuk OFF; tanpa data OFF"
                  " jendela bisa terlalu pendek untuk verifikasi AC mati.")
        off = [p[2] for p in s if abs(p[3] - p[2]) < 0.75]
        noise = statistics.pstdev(off) if len(off) > 10 else 0.2
        print(f"  derau grille saat AC mati (sd): {noise:.2f} C")

        rec = choose(changes, noise)
        if rec:
            print(f"  REKOMENDASI (dari semua {len(evs)} kejadian): verify_window_s={rec[0]}, verify_delta_c={rec[1]}"
                  f" (perubahan terkecil {rec[2]:.1f} C)")
        else:
            print("  Tidak ada jendela <= 600 s yang konsisten. Cek posisi sensor grille (harus di aliran keluar).")
            rc = 2
        # Leave-one-out: ambang dari kejadian lain, diuji ke kejadian yang ditinggalkan
        if len(evs) >= 3:
            ok = {"on": 0, "off": 0}
            for i, (kind, t) in enumerate(evs):
                r = choose(changes[:i] + changes[i + 1:], noise)
                passed = r is not None and changes[i][r[0]] >= r[1]
                ok[kind] += passed
                if not passed:
                    why = "tidak ada ambang dari kejadian lain" if r is None else \
                        f"perubahan {changes[i][r[0]]:.1f} C < {r[1]} C dalam {r[0]} s"
                    print(f"    gagal LOO: {kind.upper()} up_ms={t} ({why})")
            print(f"  Uji leave-one-out: ON {ok['on']}/{n_on}, OFF {ok['off']}/{n_off}")
            lulus = ok["on"] == n_on and ok["off"] == n_off and n_on >= 5 and n_off >= 5
            print(f"  P3 {'LULUS' if lulus else 'BELUM LULUS'} (butuh semua lulus LOO, minimal 5 ON dan 5 OFF)")
            if not lulus:
                rc = 2
        else:
            print("  Kejadian < 3: uji leave-one-out tidak bisa dihitung. Kumpulkan minimal 5 ON dan 5 OFF.")
            rc = 2
    return rc


if __name__ == "__main__":
    sys.exit(main())
