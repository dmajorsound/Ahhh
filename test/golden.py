#!/usr/bin/env python3
# Rationale (2026-12-14, PR #2, test gaps from the Dec 2026 review): fingerprint = hash + level per channel and 50 ms, so a
# change shows where and how much.
"""SOUND REFERENCE: has the sound of Ahh! changed?

test/runcases.sh only checks that the generated C++ plays exactly like the script. If the script itself changes the
sound by accident, both change the same way and that test stays green. This test compares against a frozen
reference instead - a fingerprint of every case as a released version played it - like a null test against an
approved print.

    python3 test/golden.py <ahhtools>            compare (exit code 1 when a case sounds different)
    python3 test/golden.py <ahhtools> --update   freeze the current sound as the new reference (only after a
                                                 change that is MEANT to change the sound; say where and how much)

Cases: test/cases (stereo), test/cases51 (5.1), test/casesatmos (7.1 and Dolby Atmos 5.1.2 ... 9.1.6). Each case is
rendered with "ahhtools render" (built-in 3 s test signal, 48 kHz). The fingerprint in test/golden/<set>/<case>.json:
  - sha256 of the output samples: equal = bit-identical
  - per channel the level (RMS, dB) of every 50 ms and the peak: shows WHERE and BY HOW MUCH the sound moved
A different hash with levels within 0.001 dB counts as "same sound" (another machine or compiler can round the last
bit differently); anything more is a change.
"""
import hashlib
import json
import math
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SETS = ["cases", "cases51", "casesatmos"]
CHANNELS = [2, 6, 8, 8, 10, 10, 12, 14, 16]   # per output format, slider 136 (0 stereo ... 8 9.1.6)
# channel names per output format, in the order Ahh! writes them (labels for the report only)
NAMES = ["L R", "L R C LFE Ls Rs", "L R C LFE Lss Rss Lrs Rrs", "L R C LFE Ls Rs Ltm Rtm",
         "L R C LFE Ls Rs Ltf Rtf Ltr Rtr", "L R C LFE Lss Rss Lrs Rrs Ltm Rtm",
         "L R C LFE Lss Rss Lrs Rrs Ltf Rtf Ltr Rtr", "L R C LFE Lss Rss Lrs Rrs Lw Rw Ltf Rtf Ltr Rtr",
         "L R C LFE Lss Rss Lrs Rrs Lw Rw Ltf Rtf Ltm Rtm Ltr Rtr"]
BLOCK = 2400            # 50 ms at 48 kHz
TOL_DB = 0.001          # level difference that still counts as the same sound
FLOOR_DB = -200.0       # silence


def db(x):
    return round(20 * math.log10(x), 4) if x > 1e-10 else FLOOR_DB


def format_of(case):
    fmt = 0
    for line in open(case):
        p = line.split()
        if len(p) == 2 and p[0] == "136":
            fmt = int(float(p[1]))
    return fmt if 0 <= fmt <= 8 else 0


def fingerprint(tool, case):
    fmt = format_of(case)
    nc = CHANNELS[fmt]
    with tempfile.TemporaryDirectory() as td:
        out = os.path.join(td, "out.f64")
        subprocess.run([tool, "render", case, out], check=True, stdout=subprocess.DEVNULL)
        raw = open(out, "rb").read()
    x = struct.unpack("<%dd" % (len(raw) // 8), raw)
    frames = len(x) // nc
    names = NAMES[fmt].split()
    levels, peaks = {}, {}
    for c in range(nc):
        ch = x[c::nc]
        peaks[names[c]] = db(max(abs(v) for v in ch))
        levels[names[c]] = [db(math.sqrt(sum(v * v for v in ch[b:b + BLOCK]) / BLOCK))
                            for b in range(0, frames - BLOCK + 1, BLOCK)]
    return {"channels": nc, "frames": frames, "sha256": hashlib.sha256(raw).hexdigest(), "peak_db": peaks,
            "rms_db_per_50ms": levels}


def compare(ref, new):
    """returns (same_sound, text)"""
    if ref["sha256"] == new["sha256"]:
        return True, "bit-identical"
    if ref["channels"] != new["channels"] or ref["frames"] != new["frames"]:
        return False, "different length or channel count"
    worst = (0.0, "", 0)
    for ch, blocks in ref["rms_db_per_50ms"].items():
        for i, (a, b) in enumerate(zip(blocks, new["rms_db_per_50ms"][ch])):
            d = abs(a - b)
            if d > worst[0]:
                worst = (d, ch, i)
    for ch, a in ref["peak_db"].items():
        d = abs(a - new["peak_db"][ch])
        if d > worst[0]:
            worst = (d, ch + " (peak)", -1)
    if worst[0] <= TOL_DB:
        return True, "same sound (last bits differ, levels within %.3f dB)" % TOL_DB
    where = "peak" if worst[2] < 0 else "at %.2f s" % (worst[2] * BLOCK / 48000)
    return False, "CHANGED: up to %.3f dB in %s %s" % (worst[0], worst[1], where)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    tool, update = sys.argv[1], "--update" in sys.argv[2:]
    bad = 0
    for s in SETS:
        cdir, gdir = os.path.join(HERE, s), os.path.join(HERE, "golden", s)
        os.makedirs(gdir, exist_ok=True)
        for f in sorted(os.listdir(cdir)):
            if not f.endswith(".txt"):
                continue
            name = f[:-4]
            new = fingerprint(tool, os.path.join(cdir, f))
            gpath = os.path.join(gdir, name + ".json")
            if update:
                with open(gpath, "w") as g:
                    json.dump(new, g, separators=(",", ":"))
                    g.write("\n")
                print("%-11s %-24s frozen (%d channels)" % (s, name, new["channels"]))
                continue
            if not os.path.exists(gpath):
                print("%-11s %-24s NO REFERENCE (run with --update to freeze it)" % (s, name))
                bad += 1
                continue
            ok, text = compare(json.load(open(gpath)), new)
            print("%-11s %-24s %s" % (s, name, text))
            bad += 0 if ok else 1
    if not update:
        print("FAIL %d" % bad if bad else "OK: the sound is unchanged")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
