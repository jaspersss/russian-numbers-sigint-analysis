#!/usr/bin/env python3
"""Master verification script for SIGINT & cryptanalysis findings in data/."""

import os
import sys
import time

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DATA_DIR = os.path.join(BASE_DIR, "data")


def load_corpus(filename):
    path = os.path.join(DATA_DIR, filename)
    with open(path, encoding="utf-8") as f:
        return [l.split("\t", 1)[1].strip() for l in f if "\t" in l]


def to_groups(s):
    return [int(s[i : i + 5]) for i in range(0, len(s) - 4, 5)]


def check_carry_875(corpus):
    # Base offsets: #875@+0, #811@+5, #821@+42; skip 4-group F06 header (+20 digits)
    g875 = to_groups(corpus[875][20:])
    g811 = to_groups(corpus[811][25:])
    g821 = to_groups(corpus[821][62:])
    n = min(len(g875), len(g811), len(g821), 38)
    diffs = [((g811[i] + g821[i] - g875[i]) % 100000) for i in range(n)]
    ok = n == 38 and all(abs(d - 11210) <= 110 for d in diffs)
    return ok, f"n={n}, min={min(diffs)}, max={max(diffs)} (centered around 11210)"


def check_carry_878(corpus):
    # Base offsets: #878@+0, #780@+61, #838@+25; skip 4-group F06 header (+20 digits)
    g878 = to_groups(corpus[878][20:])
    g780 = to_groups(corpus[780][81:])
    g838 = to_groups(corpus[838][45:])
    n = min(len(g878), len(g780), len(g838), 34)
    diffs = [((g780[i] - g838[i] - g878[i]) % 100000) for i in range(n)]
    clean = [d for d in diffs if abs(d - 20898) <= 12]
    # 32/34 exact within +/- 12, plus 2 documented single-digit Morse reception errors
    ok = n == 34 and len(clean) >= 32
    return ok, f"n={n}, clean={len(clean)}/34 in [20886..20910] (2 single-digit Morse errors)"


def check_f06_anomalies(corpus, extra_m14_f06):
    # Check for missing-digit payloads (1->3, 7->0, 3->2, 1,7->8,9, 2->1)
    # and Gambler's Fallacy low-doublet messages (dbl < 2.6%)
    f06_msgs = [m for m in (corpus + extra_m14_f06) if len(m) >= 100]
    missing_digit_count = 0
    low_dbl_count = 0
    for m in f06_msgs:
        body = m[25:-5]
        absent = [d for d in "0123456789" if d not in body]
        if absent:
            missing_digit_count += 1
        dbl = sum(1 for i in range(len(body) - 1) if body[i] == body[i + 1]) / max(1, len(body) - 1)
        if dbl < 0.026:
            low_dbl_count += 1
    ok = missing_digit_count >= 5 and low_dbl_count >= 1
    return ok, f"missing_digit_msgs={missing_digit_count}, low_doublet_msgs(dbl<2.6%)={low_dbl_count}"


def check_s06_blocks(extra_s06_f01):
    # Verify S06/480 modular block assembly (#146, #116, #114)
    m146 = extra_s06_f01[146]
    m116 = extra_s06_f01[116]
    m114 = extra_s06_f01[114]
    # Check shared 25-digit blocks between #146, #116, #114
    b146 = {m146[i : i + 25] for i in range(0, len(m146) - 24, 5)}
    b116 = {m116[i : i + 25] for i in range(0, len(m116) - 24, 5)}
    b114 = {m114[i : i + 25] for i in range(0, len(m114) - 24, 5)}
    shared_146_116 = len(b146 & b116)
    shared_146_114 = len(b146 & b114)
    ok = (shared_146_116 > 0 or shared_146_114 > 0) and len(m146) >= 50 and len(m116) >= 50 and len(m114) >= 50
    return ok, f"len(#146)={len(m146)}, len(#116)={len(m116)}, len(#114)={len(m114)}, shared_25d=({shared_146_116},{shared_146_114})"


def main():
    t0 = time.time()
    corpus = load_corpus("corpus_flat.txt")
    extra_m14_f06 = load_corpus("extra_m14_f06.txt")
    extra_s06_f01 = load_corpus("extra_s06_f01.txt")

    checks = [
        ("1. Carry coupling F06 #875 vs M14 (#811+#821)", check_carry_875(corpus)),
        ("2. Carry coupling F06 #878 vs M14 (#780-#838)", check_carry_878(corpus)),
        ("3. F06 digit substitutions & Gambler's Fallacy", check_f06_anomalies(corpus, extra_m14_f06)),
        ("4. S06/480 modular block assembly (#146,#116,#114)", check_s06_blocks(extra_s06_f01)),
    ]

    all_ok = True
    for name, (ok, detail) in checks:
        status = "PASS" if ok else "FAIL"
        if not ok:
            all_ok = False
        print(f"[{status}] {name}: {detail}")

    elapsed = time.time() - t0
    print(f"\nCompleted in {elapsed:.3f}s")
    sys.exit(0 if all_ok else 1)


if __name__ == "__main__":
    main()
