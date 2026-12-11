#!/usr/bin/env python3
import re
from collections import Counter, defaultdict

# 1. Inspecteer top OTP-paren uit no_russian_ciphers.tsv
ciphers = {}
with open("data/no_archive/no_russian_ciphers.tsv", encoding="utf-8", errors="replace") as f:
    next(f)
    for line in f:
        cols = line.rstrip("\r\n").split("\t")
        if len(cols) >= 7:
            ciphers[int(cols[0])] = cols

pairs = [
    (13865, 0, 14093, 0),
    (7782,  0, 7783,  0),
    (14443, 0, 15256, 5),
    (11789, 15, 15830, 0),
    (7824,  10, 7874, 0),
]

print("=== 1. FORENSISCHE CHECK TOP-5 N&O OTP-PAREN ===")
for id1, o1, id2, o2 in pairs:
    if id1 not in ciphers or id2 not in ciphers:
        continue
    c1, c2 = ciphers[id1], ciphers[id2]
    d1, d2 = c1[6][20+o1:], c2[6][20+o2:]
    span = min(len(d1), len(d2), 200)
    diffs = [(int(d1[k]) - int(d2[k])) % 10 for k in range(span)]
    dist = dict(sorted(Counter(diffs).items()))
    print(f"\n  Paar #{id1} (N&O#{c1[1]} {c1[2]} {c1[4]})@+{o1} vs #{id2} (N&O#{c2[1]} {c2[2]} {c2[4]})@+{o2}")
    print(f"    (A-B) mod 10 (span={span}): {dist}")
    print(f"    A[:60]: {' '.join(c1[6][i:i+5] for i in range(0, min(60, len(c1[6])), 5))}")
    print(f"    B[:60]: {' '.join(c2[6][i:i+5] for i in range(0, min(60, len(c2[6])), 5))}")

# 2. Ontleed alle 9.920 militaire Monolith / Buzzer / Pip / Squeaky Wheel logs
print("\n=== 2. ONTLEDING RUSSISCH MILITAIR COMMANDONETWERK (S28 / S30 / S32) ===")
cs_cnt = Counter()
cw_cnt = Counter()
unit_cnt = Counter()
unit_stations = defaultdict(set)
monolith_examples = []

# Patroon voor Russische militaire boodschap: CALLSIGN + 5- of 8-cijferige ID + CODEWOORD + 2x4 cijfers
rx_mil = re.compile(
    r'\b([A-ZА-ЯЁ]{4,6})\s+(\d{5}|\d{8})\s+([A-ZА-ЯЁ\-]{3,20})\s+(\d{4})\s+(\d{4})\b'
)
rx_unit8 = re.compile(r'\b(\d{8})\b')

with open("data/no_archive/no_russian_military.tsv", encoding="utf-8", errors="replace") as f:
    next(f)
    for line in f:
        cols = line.rstrip("\r\n").split("\t")
        if len(cols) < 8:
            continue
        _, issue, st, _, _, _, _, raw = cols
        up = raw.upper()

        for u in rx_unit8.findall(up):
            # Filter kalenderdatums (20000101..20261231) en DDMMYYYY eruit
            if u.startswith(("199", "200", "201", "202")):
                continue
            unit_cnt[u] += 1
            unit_stations[u].add(st)

        m = rx_mil.search(up)
        if m:
            cs, uid, cw, g1, g2 = m.groups()
            cs_cnt[cs] += 1
            cw_cnt[cw] += 1
            if cw in ("MONOLITH", "МОНОЛИТ", "UZOR", "УЗОР") and len(monolith_examples) < 10:
                monolith_examples.append(f"N&O#{issue} [{st}]: {m.group(0)}")

print("Top-15 militaire callsigns:", cs_cnt.most_common(15))
print("Top-25 Russische codewoorden:", cw_cnt.most_common(25))
print("Top-15 8-cijferige eenheidscodes (zonder datums):")
for u, c in unit_cnt.most_common(15):
    print(f"  {u}: {c}x -> stations {sorted(unit_stations[u])}")
print("Voorbeelden van MONOLITH / UZOR commando's:")
for ex in monolith_examples:
    print(" ", ex)
