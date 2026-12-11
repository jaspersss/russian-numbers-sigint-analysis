#!/usr/bin/env python3
orig = {}
with open("data/corpus_flat.txt", encoding="utf-8", errors="replace") as f:
    for idx, line in enumerate(f):
        if idx in (780, 811, 821, 838, 875, 878):
            orig[idx] = line.rstrip("\r\n").split("\t", 1)[1].strip()

print("=== STAP 1B: EXACT RESTPATROON (MET CARRY) ROND 11200 (#875) EN 20900 (#878) ===")
def show_residuals(label, a, oa, b, ob, c, oc, sgn, center):
    span = min(len(a) - oa, len(b) - ob, len(c) - oc)
    n_grps = (span - 20) // 5
    res = []
    for g in range(n_grps):
        va = int(a[oa + 20 + 5*g : oa + 20 + 5*g + 5])
        vb = int(b[ob + 20 + 5*g : ob + 20 + 5*g + 5])
        vc = int(c[oc + 20 + 5*g : oc + 20 + 5*g + 5])
        diff = (va + sgn * vb - vc) % 100000
        delta = diff - center
        if delta > 50000: delta -= 100000
        res.append(delta)
    print(f"  {label} (t.o.v. {center}):")
    print("   ", " ".join(f"{x:+d}" for x in res))

show_residuals("F06 #875", orig[811], 5, orig[821], 42, orig[875], 0, +1, 11200)
show_residuals("F06 #878", orig[780], 61, orig[838], 25, orig[878], 0, -1, 20900)

print("\n=== STAP 3: FORENSISCHE CHECK OP DE 5 F06-CIJFERVERVANGINGEN ===")
targets = {
    102: ("1->3", "1"),
    118: ("7->0", "7"),
    121: ("3->2", "3"),
    131: ("1,7->8,9", "17"),
    499: ("2->1", "2"),
}
with open("data/extra_m14_f06.txt", encoding="utf-8", errors="replace") as f:
    for idx, line in enumerate(f):
        if idx in targets:
            url, d = line.rstrip("\r\n").split("\t", 1)
            d = d.strip()
            lbl, miss_chars = targets[idx]
            hdr, body, tail = d[:20], d[20:-20], d[-20:]
            print(f"  extra#{idx} ({url.rstrip('/').split('/')[-1]}, len={len(d)}, patroon {lbl}):")
            print(f"    Kop  (0..19)   : {' '.join(hdr[i:i+5] for i in range(0, 20, 5))}")
            print(f"    Einde (laatste): {' '.join(tail[i:i+5] for i in range(0, 20, 5))}")
            for ch in miss_chars:
                pos = [i for i, x in enumerate(d) if x == ch]
                print(f"    Cijfer '{ch}' komt {len(pos)}x voor op posities: {pos} (in romp pos 20..{len(d)-21}: {body.count(ch)}x)")
