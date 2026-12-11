#!/usr/bin/env python3
import re
from collections import Counter

print("=== 1. ZUIVERE OTP DEPTH-OF-2 KANDIDATEN (ZONDER XPA/XPB & ZONDER BLOK-KOPIE) ===")
hits = []
with open("notes/no_russian_report.txt", encoding="utf-8", errors="replace") as f:
    for line in f:
        if "[ECHTE-DEPTH-OF-2]" not in line:
            continue
        if any(x in line for x in ("XPA", "XPB", "M01")):
            continue
        m_chi = re.search(r"chi2=([0-9.]+)", line)
        m_z = re.search(r"\(0=([0-9.]+)%", line)
        if m_chi and m_z:
            chi = float(m_chi.group(1))
            z = float(m_z.group(1))
            if chi >= 85.0 and z < 25.0:
                hits.append((chi, line.strip()))

hits.sort(reverse=True)
print(f"Gevonden zuivere OTP-kandidaten (chi2>=85, 0%<25%): {len(hits)}")
for chi, l in hits[:25]:
    print(" ", l)

print("\n=== 2. RUSSISCH MILITAIR MONOLITH / BUZZER / PIP NETWERK (N&O ARCHIEF) ===")
stations = Counter()
callsigns = Counter()
prefixes = Counter()
codewords = Counter()
total = 0

with open("data/no_archive/no_russian_military.tsv", encoding="utf-8", errors="replace") as f:
    next(f)
    for line in f:
        cols = line.rstrip("\r\n").split("\t")
        if len(cols) < 8:
            continue
        total += 1
        _, issue, st, cs, pref, cw, extra, raw = cols
        if st: stations[st] += 1
        if cs: callsigns[cs] += 1
        if pref: prefixes[pref] += 1
        if cw and len(cw) >= 3: codewords[cw.upper()] += 1

print(f"Totaal militaire logregels: {total}")
print("Top-10 stations:", stations.most_common(10))
print("Top-15 callsigns:", callsigns.most_common(15))
print("Top-15 8-cijferige prefixes:", prefixes.most_common(15))
print("Top-25 codewoorden:", codewords.most_common(25))
