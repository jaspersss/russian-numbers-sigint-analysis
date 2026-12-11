#!/usr/bin/env python3
import os
from collections import Counter

def load_corpus(path, src_name):
    out = []
    if not os.path.exists(path):
        return out
    with open(path, encoding="utf-8", errors="replace") as f:
        for idx, line in enumerate(f):
            if "\t" not in line:
                continue
            url, dig = line.rstrip("\r\n").split("\t", 1)
            d = dig.strip()
            if len(d) < 50:
                continue
            low = url.lower()
            net = "m14" if "/m14/" in low else ("f06" if "/f06/" in low else "other")
            out.append({
                "src": src_name,
                "id": idx,
                "net": net,
                "url": url,
                "d": [int(c) for c in d],
            })
    return out

orig = load_corpus("data/corpus_flat.txt", "orig")
extra = load_corpus("data/extra_m14_f06.txt", "extra")
m14_msgs = [m for m in (orig + extra) if m["net"] == "m14"]

print(f"Geladen: {len(m14_msgs)} M14-berichten (read-only).\n")

# ==============================================================================
# 1. VOLLEDIGE GROEPSONTLEDING VAN #875 EN #878 (INCL. HEADER POS 0..29)
# ==============================================================================
def dump_hit(title, a, oa, b, ob, c, oc, sign_b):
    span = min(len(a["d"]) - oa, len(b["d"]) - ob, len(c["d"]) - oc)
    comb = [
        (a["d"][oa + k] + sign_b * b["d"][ob + k] - c["d"][oc + k]) % 10
        for k in range(span)
    ]
    print(f"=== 1. {title} (span={span}) ===")
    for g in range(0, span - 4, 5):
        grp = "".join(str(x) for x in comb[g:g+5])
        tag = "  <-- HEADER" if g < 20 else ""
        print(f"  Groep {g//5:2d} (pos {g:3d}..{g+4:3d}): {grp}{tag}")
    print()
    return comb

comb875 = dump_hit("F06 #875 (#811@+5 + #821@+42 - #875@+0)", orig[811], 5, orig[821], 42, orig[875], 0, +1)
comb878 = dump_hit("F06 #878 (#780@+61 - #838@+25 - #878@+0)", orig[780], 61, orig[838], 25, orig[878], 0, -1)

# ==============================================================================
# 2. DIRECTE VOORTZETTING VAN RESTANT #811 (OP #875) EN #838 (OP #878)
# ==============================================================================
print("=== 2. DIRECTE VOORTZETTING VAN STAART #811 EN #838 ===")
def check_tail(label, known_msg, known_off, target_msg, target_pos, max_col_idx):
    rem_len = min(len(known_msg["d"]) - known_off, len(target_msg["d"]) - target_pos)
    c_tail = target_msg["d"][target_pos : target_pos + rem_len]
    k_tail = known_msg["d"][known_off : known_off + rem_len]
    cols = [k for k in range(rem_len) if ((target_pos + k) % 5) <= max_col_idx]
    hits = []
    for m in m14_msgs:
        for ob in range(0, len(m["d"]) - rem_len + 1):
            hp = sum(1 for k in cols if (k_tail[k] + m["d"][ob + k] - c_tail[k]) % 10 in (0, 1, 2, 3, 9))
            hm = sum(1 for k in cols if (k_tail[k] - m["d"][ob + k] - c_tail[k]) % 10 in (0, 1, 2, 3, 9))
            if hp >= len(cols) - 2:
                hits.append((hp, len(cols), "+", m["src"], m["id"], ob))
            if hm >= len(cols) - 2:
                hits.append((hm, len(cols), "-", m["src"], m["id"], ob))
    hits.sort(reverse=True)
    print(f"  {label} (rem={rem_len} cijfers, {len(cols)} frameposities):")
    if hits:
        for sc, tot, sgn, src, mid, ob in hits[:5]:
            print(f"    -> {sc}/{tot} | {sgn} {src}#{mid}@+{ob}")
    else:
        print("    -> Geen directe voortzetting gevonden.")

check_tail("#875 pos 213..264 met #811@+218", orig[811], 218, orig[875], 213, 2)
check_tail("#878 pos 194..259 met #838@+219", orig[838], 219, orig[878], 194, 3)

# ==============================================================================
# 3. MEET-IN-THE-MIDDLE SCAN OVER REST VAN #875 EN #878 (POS 200..1100)
# ==============================================================================
print("\n=== 3. MEET-IN-THE-MIDDLE SCAN OP POS 200..1100 ===")
def mitm_scan(target_msg, label, fp):
    WIN = 140
    fcols = [p for p in range(WIN) if (p % 5) <= 2]
    p0, p1, p2, p3, p4, p5, p6, p7 = fcols[:8]
    f0, f1, f2, f3, f4, f5, f6, f7 = [fp[p % 5] for p in fcols[:8]]

    b_index = {}
    slices = []
    for m in m14_msgs:
        max_o = min(65, len(m["d"]) - WIN)
        for o in range(max_o):
            sl = m["d"][o : o + WIN]
            slices.append((m["src"], m["id"], o, sl))
            key = (sl[p0], sl[p1], sl[p2], sl[p3], sl[p4], sl[p5], sl[p6], sl[p7])
            b_index.setdefault(key, []).append((m["src"], m["id"], o, sl))

    cd = target_msg["d"]
    found = []
    for start_p in range(200, len(cd) - WIN, 5):
        c_win = cd[start_p : start_p + WIN]
        c0, c1, c2, c3 = (c_win[p0] + f0) % 10, (c_win[p1] + f1) % 10, (c_win[p2] + f2) % 10, (c_win[p3] + f3) % 10
        c4, c5, c6, c7 = (c_win[p4] + f4) % 10, (c_win[p5] + f5) % 10, (c_win[p6] + f6) % 10, (c_win[p7] + f7) % 10

        for s_src, s_id, s_off, a_sl in slices:
            kp = (
                (c0 - a_sl[p0]) % 10, (c1 - a_sl[p1]) % 10, (c2 - a_sl[p2]) % 10, (c3 - a_sl[p3]) % 10,
                (c4 - a_sl[p4]) % 10, (c5 - a_sl[p5]) % 10, (c6 - a_sl[p6]) % 10, (c7 - a_sl[p7]) % 10,
            )
            if kp in b_index:
                for b_src, b_id, b_off, b_sl in b_index[kp]:
                    if s_src == b_src and s_id == b_id:
                        continue
                    sc = sum(1 for p in fcols if (a_sl[p] + b_sl[p] - c_win[p]) % 10 in (0, 1, 2, 3, 9))
                    if sc >= 68:
                        found.append((sc, len(fcols), start_p, "A+B-C", s_src, s_id, s_off, b_src, b_id, b_off))

            km = (
                (a_sl[p0] - c0) % 10, (a_sl[p1] - c1) % 10, (a_sl[p2] - c2) % 10, (a_sl[p3] - c3) % 10,
                (a_sl[p4] - c4) % 10, (a_sl[p5] - c5) % 10, (a_sl[p6] - c6) % 10, (a_sl[p7] - c7) % 10,
            )
            if km in b_index:
                for b_src, b_id, b_off, b_sl in b_index[km]:
                    if s_src == b_src and s_id == b_id:
                        continue
                    sc = sum(1 for p in fcols if (a_sl[p] - b_sl[p] - c_win[p]) % 10 in (0, 1, 2, 3, 9))
                    if sc >= 68:
                        found.append((sc, len(fcols), start_p, "A-B-C", s_src, s_id, s_off, b_src, b_id, b_off))

    found.sort(reverse=True)
    print(f"  {label}: {len(found)} treffers (>=81% van 84 frameposities)")
    for sc, tot, sp, mode, asrc, aid, aoff, bsrc, bid, boff in found[:6]:
        print(f"    pos {sp:4d}..{sp+WIN:4d} | {sc}/{tot} ({sc/tot*100:.1f}%) | {mode} | {asrc}#{aid}@+{aoff} & {bsrc}#{bid}@+{boff}")

mitm_scan(orig[875], "F06 #875 (frame [1,1,2])", [1, 1, 2])
mitm_scan(orig[878], "F06 #878 (frame [2,1,0])", [2, 1, 0])

# ==============================================================================
# 4. PAYLOAD-STATISTIEK VAN #875 & CHRONOLOGIE ZOMER 2021
# ==============================================================================
print("\n=== 4. PAYLOAD-ANALYSE #875 (GROEP 4..41) & M14/952 CHRONOLOGIE ===")
pairs875 = [f"{comb875[g+3]}{comb875[g+4]}" for g in range(20, 210, 5)]
cnt = Counter(pairs875)
rep = {k: v for k, v in cnt.items() if v > 1}
ioc = sum(v * (v - 1) for v in cnt.values()) / (len(pairs875) * (len(pairs875) - 1))
print(f"  38 payload-paren: {' '.join(pairs875)}")
print(f"  Herhaalde paren : {rep if rep else 'geen'} | IoC = {ioc:.4f} (random = 0.0100)")

if os.path.exists("data/m14_f06_metadata.tsv"):
    print("\n  M14/952 uitzendingen mei - september 2021:")
    rows = []
    with open("data/m14_f06_metadata.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            p = line.rstrip("\r\n").split("\t")
            if len(p) >= 8 and p[1].lower() == "m14" and "2021-05" <= p[3] <= "2021-09":
                rows.append(p)
    rows.sort(key=lambda r: r[3])
    for r in rows:
        tag = "  <--- GEKOPPELD AAN F06" if r[0] in ("780", "811", "821", "838") else ""
        print(f"    #{int(r[0]):3d} | {r[3]} | len={len(r[7]):3d} | start={r[7][:15]}{tag}")
