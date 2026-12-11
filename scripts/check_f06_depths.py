#!/usr/bin/env python3
import os

def load_f06(path, src_name):
    out = []
    if not os.path.exists(path):
        return out
    with open(path, encoding="utf-8", errors="replace") as f:
        for idx, line in enumerate(f):
            if "\t" not in line:
                continue
            url, dig = line.rstrip("\r\n").split("\t", 1)
            d = dig.strip()
            if len(d) < 100 or "/f06/" not in url.lower():
                continue
            sched = url.rstrip("/").split("/")[-1]
            out.append({
                "src": src_name,
                "id": idx,
                "sched": sched,
                "url": url,
                "d": [int(c) for c in d],
            })
    return out

f06_all = load_f06("data/corpus_flat.txt", "orig") + load_f06("data/extra_m14_f06.txt", "extra")
by_key = {(m["src"], m["id"]): m for m in f06_all}

print("=== 1. ONTLEDING VAN DE 6 F06-PAREN (HERHALING VS. DEPTH-OF-2) ===")
pairs = [
    (("extra", 16), ("extra", 44)),
    (("extra", 571), ("extra", 624)),
    (("extra", 572), ("extra", 625)),
    (("extra", 575), ("extra", 620)),
    (("extra", 588), ("extra", 660)),
    (("extra", 589), ("extra", 661)),
]
for k1, k2 in pairs:
    if k1 not in by_key or k2 not in by_key:
        continue
    m1, m2 = by_key[k1], by_key[k2]
    span = min(len(m1["d"]), len(m2["d"]))
    f_cols = [p for p in range(20, span) if (p % 5) <= 2]
    p_cols = [p for p in range(20, span) if (p % 5) >= 3]
    f_zero = sum(1 for p in f_cols if m1["d"][p] == m2["d"][p])
    p_zero = sum(1 for p in p_cols if m1["d"][p] == m2["d"][p])
    hdr_diff = sum(1 for p in range(20) if m1["d"][p] != m2["d"][p])
    verdict = "HERHALING / RETRANSMISSIE" if p_zero / len(p_cols) > 0.80 else "ECHTE DEPTH-OF-2 (SLEUTELHERGEBRUIK)"
    print(f"  {k1[0]}#{k1[1]} vs {k2[0]}#{k2[1]} ({m1['sched']}, len={len(m1['d'])}/{len(m2['d'])}):")
    print(f"    Header (0..19) verschillen: {hdr_diff}/20 | Frame gelijk: {f_zero}/{len(f_cols)} ({f_zero/len(f_cols)*100:.1f}%) | Payload gelijk: {p_zero}/{len(p_cols)} ({p_zero/len(p_cols)*100:.1f}%) -> {verdict}")

print("\n=== 2. SNELLE DRIEHOEKSCHECK BINNEN SCHEDULE 60146 (HASHTABEL) ===")
s60146 = [m for m in f06_all if m["sched"] == "60146" and len(m["d"]) >= 250]
print(f"  Aantal F06/60146 berichten: {len(s60146)}")

for label, p_start, p_end in [("VOOR (pos 20..220)", 20, 220), ("ACHTER (pos 220..420)", 220, 420)]:
    cols = [p for p in range(p_start, p_end) if (p % 5) <= 2]
    idx_c4 = {}
    for ci, mc in enumerate(s60146):
        if len(mc["d"]) < p_end:
            continue
        sig4 = (mc["d"][cols[0]], mc["d"][cols[1]], mc["d"][cols[2]], mc["d"][cols[3]])
        idx_c4.setdefault(sig4, []).append(ci)

    hits = []
    allowed = (0, 1, 2, 9)
    for i in range(len(s60146)):
        if len(s60146[i]["d"]) < p_end:
            continue
        da = s60146[i]["d"]
        for j in range(i + 1, len(s60146)):
            if len(s60146[j]["d"]) < p_end:
                continue
            db = s60146[j]["d"]
            for sgn, sname in ((1, "A+B-C"), (-1, "A-B-C")):
                base = [(da[cols[q]] + sgn * db[cols[q]]) % 10 for q in range(4)]
                for r0 in allowed:
                    c0 = (base[0] - r0) % 10
                    for r1 in allowed:
                        c1 = (base[1] - r1) % 10
                        for r2 in allowed:
                            c2 = (base[2] - r2) % 10
                            for r3 in allowed:
                                cand = idx_c4.get((c0, c1, c2, (base[3] - r3) % 10))
                                if not cand:
                                    continue
                                for k in cand:
                                    if k == i or k == j:
                                        continue
                                    dc = s60146[k]["d"]
                                    sc = sum(1 for p in cols if (da[p] + sgn * db[p] - dc[p]) % 10 in (0, 1, 2, 3, 9))
                                    if sc >= int(len(cols) * 0.78):
                                        hits.append((sc, len(cols), sname, s60146[i], s60146[j], s60146[k]))
    hits.sort(key=lambda x: x[0], reverse=True)
    print(f"  [{label}] {len(hits)} treffers (>=78%):")
    for sc, tot, sname, ma, mb, mc in hits[:5]:
        print(f"    {sc}/{tot} ({sc/tot*100:.1f}%) | {sname} | {ma['src']}#{ma['id']} & {mb['src']}#{mb['id']} -> {mc['src']}#{mc['id']}")
