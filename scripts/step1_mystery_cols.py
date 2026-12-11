#!/usr/bin/env python3
from collections import Counter

def load_orig(path="data/corpus_flat.txt"):
    out = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for idx, line in enumerate(f):
            if idx in (780, 811, 821, 838, 875, 878):
                url, dig = line.rstrip("\r\n").split("\t", 1)
                out[idx] = [int(c) for c in dig.strip() if c.isdigit()]
    return out

m = load_orig()

def inspect_cols(name, a, oa, b, ob, c, oc, sign_b, frame):
    span = min(len(a) - oa, len(b) - ob, len(c) - oc)
    n_grps = (span - 20) // 5
    print("=" * 60)
    print(f"{name} | {n_grps} groepen (pos 20..{20 + n_grps*5 - 1})")
    print("=" * 60)

    print("\n1. Kolomverdeling van (A +/- B - C) mod 10:")
    for col in range(5):
        vals = [(a[oa + 20 + 5*g + col] + sign_b * b[ob + 20 + 5*g + col] - c[oc + 20 + 5*g + col]) % 10 for g in range(n_grps)]
        cnt = Counter(vals)
        print(f"   Kolom {col}: " + ", ".join(f"{k}:{v}" for k, v in cnt.most_common()))

    print("\n2. Test als 5-cijferige gehele getallen (met carry/borrow):")
    int_diffs = []
    for g in range(n_grps):
        va = int("".join(str(x) for x in a[oa + 20 + 5*g : oa + 20 + 5*g + 5]))
        vb = int("".join(str(x) for x in b[ob + 20 + 5*g : ob + 20 + 5*g + 5]))
        vc = int("".join(str(x) for x in c[oc + 20 + 5*g : oc + 20 + 5*g + 5]))
        int_diffs.append((va + sign_b * vb - vc) % 100000)
    print("   Eerste 15 verschillen (va +/- vb - vc) mod 100000:")
    print("   ", " ".join(f"{x:05d}" for x in int_diffs[:15]))
    pref3 = Counter(f"{x:05d}"[:3] for x in int_diffs)
    mod_pref3 = Counter(
        "".join(str((a[oa + 20 + 5*g + col] + sign_b * b[ob + 20 + 5*g + col] - c[oc + 20 + 5*g + col]) % 10) for col in range(3))
        for g in range(n_grps)
    )
    print("   Top-5 voorvoegsels (eerste 3 cijfers) MET carry   :", pref3.most_common(5))
    print("   Top-5 voorvoegsels (eerste 3 cijfers) ZONDER carry:", mod_pref3.most_common(5))

    print("\n3. Correlatie tussen decimaal-overdracht (carry/borrow) en -1 afwijking:")
    for col in range(3):
        hc, tc, hnc, tnc = 0, 0, 0, 0
        for g in range(n_grps):
            p = 20 + 5*g + col
            dev = ((a[oa + p] + sign_b * b[ob + p] - c[oc + p]) - frame[col]) % 10
            has_carry = (a[oa + p + 1] + b[ob + p + 1] >= 10) if sign_b == 1 else (a[oa + p + 1] - b[ob + p + 1] < 0)
            if has_carry:
                tc += 1
                if dev == 9: hc += 1
            else:
                tnc += 1
                if dev == 9: hnc += 1
        print(f"   Kolom {col}: dev=-1 bij carry={hc}/{tc} | dev=-1 zonder carry={hnc}/{tnc}")
    print()

inspect_cols("F06 #875 (#811@+5 + #821@+42 - #875@+0)", m[811], 5, m[821], 42, m[875], 0, +1, [1, 1, 2])
inspect_cols("F06 #878 (#780@+61 - #838@+25 - #878@+0)", m[780], 61, m[838], 25, m[878], 0, -1, [2, 1, 0])
