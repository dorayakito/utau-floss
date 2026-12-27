#!/usr/bin/env python3
# Compares the outputs that utau_engine_bench --dump wrote for two builds of the engines.
# Usage: compare_dumps.py PREFIX_A PREFIX_B  (reads PREFIX.<engine>.f32 for each engine)
import math
import struct
import sys

a_prefix, b_prefix = sys.argv[1], sys.argv[2]
worst = -math.inf
for engine in ["tainah", "w4u", "macres", "psola"]:
    with open(f"{a_prefix}.{engine}.f32", "rb") as fa, open(f"{b_prefix}.{engine}.f32", "rb") as fb:
        da, db = fa.read(), fb.read()
    if len(da) != len(db):
        print(f"{engine:7s} different lengths: {len(da) // 4} and {len(db) // 4} samples")
        worst = math.inf
        continue
    a = struct.unpack(f"{len(da) // 4}f", da)
    b = struct.unpack(f"{len(db) // 4}f", db)
    peak = max(abs(x) for x in a) or 1.0
    diffs = [abs(x - y) for x, y in zip(a, b)]
    biggest = max(diffs)
    same = sum(1 for d in diffs if d == 0.0)
    db_text = "identical" if biggest == 0 else f"{20 * math.log10(biggest / peak):.0f} dB below the peak"
    print(f"{engine:7s} {100 * same / len(a):6.2f}% samples identical, largest difference {db_text}")
    if biggest > 0:
        worst = max(worst, 20 * math.log10(biggest / peak))
# Anything above -120 dB would be a real change of the sound, not rounding.
sys.exit(1 if worst > -120 else 0)
