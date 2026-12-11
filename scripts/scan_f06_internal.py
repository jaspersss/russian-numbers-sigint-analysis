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
print(f"Geladen: {len(f06_all)} F06-berichten (read-only).\n")

print("=== 1. AUTOCORRELATIE / SLEUTELHERHALING BINNEN #875 EN #878 ===")
for m in f06_all:
    if m["src"] == "orig" and m["id"] in (875, 878):
        d = m["d"]
        best = []
        for lag in range(5, len(d) - 120, 5):
            span = len(d) - lag
            cols = [p for p in range(20, span) if (p % 5) <= 2]
            zeros = sum(1 for p in cols if (d[p] - d[p + lag]) % 10 == 0)
            best.append((zeros / len(cols), zeros, len(cols), lag))
        best.sort(reverse=True)
        print(f"  orig#{m['id']} (len={len(d)}): top-3 verschuivingen (random = 10.0%)")
        for r, z, tot, lg in best[:3]:
            print(f"    lag=+{lg:4d}: {z:3d}/{tot:3d} ({r*100:.1f}%) nullen in framekolommen")

print("\n=== 2. PAARSGEWIJZE CHECK ALLE 686 F06-BERICHTEN (DEPTH OF 2) ===")
idx_map = {}
for i, m in enumerate(f06_all):
    if len(m["d"]) < 80:
        continue
    fcols = [p for p in range(20, 60) if (p % 5) <= 2]
    key = tuple(m["d"][p] for p in fcols[:10])
    idx_map.setdefault(key, []).append(i)

pair_hits = 0
for key, group in idx_map.items():
    if len(group) > 1:
        for a_i in range(len(group)):
            for b_i in range(a_i + 1, len(group)):
                ma, mb = f06_all[group[a_i]], f06_all[group[b_i]]
                span = min(len(ma["d"]), len(mb["d"]))
                cols = [p for p in range(20, span) if (p % 5) <= 2]
                zeros = sum(1 for p in cols if (ma["d"][p] - mb["d"][p]) % 10 == 0)
                if zeros / len(cols) >= 0.45:
                    print(f"  MATCH: {ma['src']}#{ma['id']} ({ma['sched']}) == {mb['src']}#{mb['id']} ({mb['sched']}) | {zeros}/{len(cols)} ({zeros/len(cols)*100:.1f}%)")
                    pair_hits += 1
if pair_hits == 0:
    print("  0 directe 1-op-1 sleutelherhalingen tussen de 686 F06-berichten.")

s60146 = [m for m in f06_all if m["sched"] == "60146" and len(m["d"]) >= 200]
print(f"\n=== 3. DRIEHOEKSCHECK (A +/- B - C) BINNEN SCHEDULE 60146 ({len(s60146)} berichten) ===")
tri_hits = 0
for i in range(len(s60146)):
    for j in range(i + 1, len(s60146)):
        for k in range(len(s60146)):
            if k == i or k == j:
                continue
            ma, mb, mc = s60146[i], s60146[j], s60146[k]
            span = min(len(ma["d"]), len(mb["d"]), len(mc["d"]))
            for label, p_start, p_end in [("VOOR (20..220)", 20, 220), ("ACHTER (220..end)", 220, span)]:
                cols = [p for p in range(p_start, p_end) if (p % 5) <= 2]
                if len(cols) < 60:
                    continue
                hp = sum(1 for p in cols if (ma["d"][p] + mb["d"][p] - mc["d"][p]) % 10 in (0, 1, 2, 3, 9))
                hm = sum(1 for p in cols if (ma["d"][p] - mb["d"][p] - mc["d"][p]) % 10 in (0, 1, 2, 3, 9))
                if hp / len(cols) >= 0.78:
                    print(f"  TREFFER [{label}] A+B-C: {hp}/{len(cols)} ({hp/len(cols)*100:.1f}%) | {ma['src']}#{ma['id']} + {mb['src']}#{mb['id']} - {mc['src']}#{mc['id']}")
                    tri_hits += 1
                if hm / len(cols) >= 0.78:
                    print(f"  TREFFER [{label}] A-B-C: {hm}/{len(cols)} ({hm/len(cols)*100:.1f}%) | {ma['src']}#{ma['id']} - {mb['src']}#{mb['id']} - {mc['src']}#{mc['id']}")
                    tri_hits += 1
if tri_hits == 0:
    print("  0 driehoeksrelaties binnen schedule 60146 zelf.")
