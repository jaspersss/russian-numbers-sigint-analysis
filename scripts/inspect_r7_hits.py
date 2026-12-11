#!/usr/bin/env python3
from collections import Counter

msgs = {}
with open("data/duplo/duplo_messages.tsv", encoding="utf-8", errors="replace") as f:
    next(f)
    for line in f:
        cols = line.rstrip("\r\n").split("\t")
        if len(cols) >= 9:
            msgs[int(cols[0])] = cols

def fmt_grps(s, n=120):
    s = s[:n]
    return " ".join(s[i:i+5] for i in range(0, len(s), 5))

print("=== 1. VOLLEDIGE INHOUD VAN notes/russian7_duplo_report.txt ===")
with open("notes/russian7_duplo_report.txt", encoding="utf-8") as f:
    print(f.read().strip())

print("\n=== 2. INSPECTIE M12 #1153 (CHI2=42.8 & 4 HERHAALDE GROEPEN) ===")
m1153 = msgs[1153][8]
grps = [m1153[15+i:15+i+5] for i in range(0, len(m1153)-15, 5) if len(m1153[15+i:15+i+5]) == 5]
dups = {g: c for g, c in Counter(grps).items() if c > 1}
print(f"  Header: {fmt_grps(m1153, 15)} | Lengte: {len(m1153)}")
print(f"  Dubbele groepen: {dups}")
print(f"  Groepen: {' '.join(grps)}")

print("\n=== 3. CHECK E07 #371@+20 vs M12 #893@+0 (VERSCHILVERDELING) ===")
a = msgs[371][8][15+20:]
b = msgs[893][8][15:]
span = min(len(a), len(b))
diffs = [(int(a[k]) - int(b[k])) % 10 for k in range(span)]
print(f"  Span={span} cijfers | Verdeling (A-B) mod 10: {dict(sorted(Counter(diffs).items()))}")
print(f"  Eerste 80 verschillen: {''.join(str(x) for x in diffs[:80])}")

print("\n=== 4. CHECK E07 #715 vs #716 (100% RETRANSMISSIE) ===")
print(f"  #715 ({msgs[715][4]}): {fmt_grps(msgs[715][8], 60)}")
print(f"  #716 ({msgs[716][4]}): {fmt_grps(msgs[716][8], 60)}")
