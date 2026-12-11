#!/usr/bin/env python3
import os

def load_tsv_chabarovsk(path):
    out = []
    if not os.path.exists(path):
        return out
    with open(path, encoding="utf-8", errors="replace") as f:
        f.readline()
        for line in f:
            p = line.rstrip("\r\n").split("\t")
            if len(p) < 8:
                continue
            idx, net, sched, date_u, time_u, freq, url, dig = p[:8]
            d = [int(c) for c in dig.strip() if c.isdigit()]
            if len(d) < 80:
                continue
            low_u, low_s = url.lower(), sched.lower()
            if "480" in low_s or "480" in low_u or "pacific" in low_s or "pacific" in low_u:
                out.append({
                    "src": f"{net.upper()}/{sched}",
                    "id": int(idx),
                    "net": net.lower(),
                    "date": date_u,
                    "d": d,
                })
    return out

def load_orig_m14_f06(path):
    m14, f06 = [], []
    if not os.path.exists(path):
        return m14, f06
    with open(path, encoding="utf-8", errors="replace") as f:
        for idx, line in enumerate(f):
            if "\t" not in line:
                continue
            url, dig = line.rstrip("\r\n").split("\t", 1)
            d = [int(c) for c in dig.strip() if c.isdigit()]
            if len(d) < 80:
                continue
            low = url.lower()
            if "/m14/952" in low:
                m14.append({"src": "M14/952", "id": idx, "net": "m14", "date": "", "d": d})
            elif "/f06/60146" in low:
                f06.append({"src": "F06/60146", "id": idx, "net": "f06", "date": "", "d": d})
    return m14, f06

chab_new = load_tsv_chabarovsk("data/s06_f01_metadata.tsv")
m14_952, f06_60146 = load_orig_m14_f06("data/corpus_flat.txt")

s06_chab = [m for m in chab_new if m["net"] == "s06"]
f01_chab = [m for m in chab_new if m["net"] == "f01"]
print("Geladen Chabarovsk-netwerk (read-only):")
print(f"  S06/480            : {len(s06_chab)} berichten")
print(f"  F01 Pacific Wkdays : {len(f01_chab)} berichten")
print(f"  M14/952 (orig)     : {len(m14_952)} berichten")
print(f"  F06/60146 (orig)   : {len(f06_60146)} berichten\n")

print("=== 1. DEPTH-OF-2 CHECK (A - B mod 10) TUSSEN CHABAROVSK-ZENDERS ===")
pool_b = chab_new + m14_952 + f06_60146
d2_hits = []
for ma in chab_new:
    da = ma["d"]
    for mb in pool_b:
        if ma is mb:
            continue
        db = mb["d"]
        for oa, ob in ((0, 0), (5, 0), (0, 5), (10, 0), (0, 10), (20, 0), (0, 20)):
            span = min(len(da) - oa, len(db) - ob, 200)
            if span < 100:
                continue
            cnt = [0] * 10
            for k in range(span):
                cnt[(da[oa + k] - db[ob + k]) % 10] += 1
            exp = span / 10.0
            chi2 = sum((c - exp) ** 2 / exp for c in cnt)
            if chi2 >= 50.0:
                d2_hits.append((chi2, 100.0 * cnt[0] / span, span, ma, oa, mb, ob))

d2_hits.sort(key=lambda x: x[0], reverse=True)
if d2_hits:
    for chi2, spct, span, ma, oa, mb, ob in d2_hits[:10]:
        print(f"  TREFFER chi2={chi2:6.1f} (0={spct:4.1f}%, span={span}) | {ma['src']}#{ma['id']}({ma['date']})@+{oa} vs {mb['src']}#{mb['id']}({mb['date']})@+{ob}")
else:
    print("  Geen 1-op-1 sleutelhergebruik (chi2 >= 50) gevonden bij standaard offsets.")

print("\n=== 2. MEET-IN-THE-MIDDLE DRIEHOEKSSCAN OP F06 #875 EN #878 (MET S06/480 & F01) ===")
cand_pool = [m for m in chab_new if ("2021" in m["date"] or m["date"] == "")] + m14_952
print(f"  Kandidaat-pool (S06/480 + F01 uit 2021 + M14/952): {len(cand_pool)} berichten")

f875 = next((m for m in f06_60146 if m["id"] == 875), None)
f878 = next((m for m in f06_60146 if m["id"] == 878), None)

def mitm_chab(target_msg, label, fp):
    if not target_msg:
        return
    WIN = 140
    fcols = [p for p in range(WIN) if (p % 5) <= 2]
    p0, p1, p2, p3, p4, p5, p6, p7 = fcols[:8]
    f0, f1, f2, f3, f4, f5, f6, f7 = [fp[p % 5] for p in fcols[:8]]

    b_index, slices = {}, []
    for m in cand_pool:
        max_o = min(65, len(m["d"]) - WIN)
        for o in range(max_o):
            sl = m["d"][o : o + WIN]
            slices.append((m, o, sl))
            b_index.setdefault((sl[p0], sl[p1], sl[p2], sl[p3], sl[p4], sl[p5], sl[p6], sl[p7]), []).append((m, o, sl))

    cd = target_msg["d"]
    found = []
    for start_p in [20] + list(range(200, len(cd) - WIN, 5)):
        c_win = cd[start_p : start_p + WIN]
        c0, c1, c2, c3 = (c_win[p0] + f0) % 10, (c_win[p1] + f1) % 10, (c_win[p2] + f2) % 10, (c_win[p3] + f3) % 10
        c4, c5, c6, c7 = (c_win[p4] + f4) % 10, (c_win[p5] + f5) % 10, (c_win[p6] + f6) % 10, (c_win[p7] + f7) % 10

        for ma, oa, a_sl in slices:
            kp = (
                (c0 - a_sl[p0]) % 10, (c1 - a_sl[p1]) % 10, (c2 - a_sl[p2]) % 10, (c3 - a_sl[p3]) % 10,
                (c4 - a_sl[p4]) % 10, (c5 - a_sl[p5]) % 10, (c6 - a_sl[p6]) % 10, (c7 - a_sl[p7]) % 10,
            )
            if kp in b_index:
                for mb, ob, b_sl in b_index[kp]:
                    if ma is mb or (ma["net"] == "m14" and mb["net"] == "m14"):
                        continue
                    sc = sum(1 for p in fcols if (a_sl[p] + b_sl[p] - c_win[p]) % 10 in (0, 1, 2, 3, 9))
                    if sc >= 68:
                        found.append((sc, len(fcols), start_p, "A+B-C", ma, oa, mb, ob))

            km = (
                (a_sl[p0] - c0) % 10, (a_sl[p1] - c1) % 10, (a_sl[p2] - c2) % 10, (a_sl[p3] - c3) % 10,
                (a_sl[p4] - c4) % 10, (a_sl[p5] - c5) % 10, (a_sl[p6] - c6) % 10, (a_sl[p7] - c7) % 10,
            )
            if km in b_index:
                for mb, ob, b_sl in b_index[km]:
                    if ma is mb or (ma["net"] == "m14" and mb["net"] == "m14"):
                        continue
                    sc = sum(1 for p in fcols if (a_sl[p] - b_sl[p] - c_win[p]) % 10 in (0, 1, 2, 3, 9))
                    if sc >= 68:
                        found.append((sc, len(fcols), start_p, "A-B-C", ma, oa, mb, ob))

    found.sort(key=lambda x: x[0], reverse=True)
    print(f"  {label}: {len(found)} treffers (>=81%) met S06/480 of F01")
    for sc, tot, sp, mode, ma, oa, mb, ob in found[:6]:
        print(f"    pos {sp:4d}..{sp+WIN:4d} | {sc}/{tot} ({sc/tot*100:.1f}%) | {mode} | {ma['src']}#{ma['id']}({ma['date']})@+{oa} & {mb['src']}#{mb['id']}({mb['date']})@+{ob}")

mitm_chab(f875, "F06 #875 (frame [1,1,2])", [1, 1, 2])
mitm_chab(f878, "F06 #878 (frame [2,1,0])", [2, 1, 0])
