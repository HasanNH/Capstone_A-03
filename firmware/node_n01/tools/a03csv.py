"""a03csv.py - pembaca CSV data node A-03 (dipakai alat lain di folder ini).

Format baris (spesifikasi firmware bagian 10): 47 kolom, kolom terakhir crc = CRC32 (zlib) dari
seluruh teks baris sebelum kolom crc, termasuk koma terakhir.
"""
import glob
import os
import zlib

COLS = ("sv,node,room,hw,boot,seq,up_ms,lag_ms,epoch,t_src,rf,cfg,"
        "t0,h0,q0,t1,h1,q1,t2,h2,q2,t3,h3,q3,"
        "g1t,g1h,g1q,g2t,g2h,g2q,g3t,g3h,g3q,g4t,g4h,g4q,"
        "heat_s,mq0_mv,mq0_sd,mq0_q,mq1_mv,mq1_sd,mq1_q,mq_gain,"
        "v5d_mv,v5a_mv,crc").split(",")

RF = {0x01: "TIME_INVALID", 0x02: "SD_FAIL", 0x04: "SLOT_MISSED", 0x08: "I2C_RECOVER",
      0x10: "MQ_NOPWR", 0x20: "TIME_REALIGN", 0x40: "ADAPTER_LOST", 0x80: "VH_OUT"}

CHANNELS = ["t0", "t1", "t2", "t3", "g1", "g2", "g3", "g4"]


def _num(s, conv=float):
    return conv(s) if s != "" else None


def parse_line(line):
    """Mengembalikan (dict, status). status: 'ok', 'skip' (komentar/header), 'crc' (CRC salah), 'bad'."""
    line = line.rstrip("\r\n")
    if not line or line.startswith("#") or line.startswith("sv,"):
        return None, "skip"
    i = line.rfind(",")
    if i < 0:
        return None, "bad"
    body, crc = line[:i + 1], line[i + 1:]
    try:
        if zlib.crc32(body.encode("utf-8")) & 0xFFFFFFFF != int(crc, 16):
            return None, "crc"
    except ValueError:
        return None, "bad"
    f = line.split(",")
    if len(f) != len(COLS):
        return None, "bad"
    r = dict(zip(COLS, f))
    try:
        r["boot"] = int(r["boot"])
        r["seq"] = int(r["seq"])
        r["up_ms"] = int(r["up_ms"])
        r["lag_ms"] = int(r["lag_ms"])
        r["epoch"] = _num(r["epoch"], int)
        r["rf"] = int(r["rf"])
        for ch in ("t0", "t1", "t2", "t3"):
            r[ch + "_q"] = int(r["q" + ch[1]])
        for g in ("g1", "g2", "g3", "g4"):
            r[g + "_q"] = int(r[g + "q"])
        r["heat_s"] = int(r["heat_s"])
        r["mq0_q"] = int(r["mq0_q"])
        r["mq1_q"] = int(r["mq1_q"])
    except ValueError:
        return None, "bad"
    return r, "ok"


def read_folder(folder):
    """Membaca semua *.CSV di folder DATA. Mengembalikan (records, stats)."""
    recs, st = [], {"files": 0, "lines": 0, "crc": 0, "bad": 0}
    files = sorted(glob.glob(os.path.join(folder, "*.CSV")) + glob.glob(os.path.join(folder, "*.csv")))
    seen = set()
    for path in files:
        if os.path.basename(path).upper() in seen:
            continue
        seen.add(os.path.basename(path).upper())
        st["files"] += 1
        with open(path, encoding="utf-8", errors="replace") as fh:
            for line in fh:
                r, s = parse_line(line)
                if s == "ok":
                    st["lines"] += 1
                    r["_file"] = os.path.basename(path)
                    recs.append(r)
                elif s in ("crc", "bad"):
                    st[s] += 1
    return recs, st


def percentile(vals, p):
    if not vals:
        return None
    v = sorted(vals)
    k = (len(v) - 1) * p / 100.0
    lo, hi = int(k), min(int(k) + 1, len(v) - 1)
    return v[lo] + (v[hi] - v[lo]) * (k - lo)
