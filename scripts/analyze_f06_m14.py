#!/usr/bin/env python3
with open("data/corpus_flat.txt", encoding="utf-8", errors="replace") as f:
    raw = [l.rstrip("\r\n").split("\t", 1) for l in f if "\t" in l]

a = raw[811][1].strip()[5:]
b = raw[821][1].strip()[42:]
c = raw[875][1].strip()[0:]
span = min(len(a), len(b), len(c))

comb = [(int(a[k]) + int(b[k]) - int(c[k])) % 10 for k in range(span)]

print("=== 1. VOLLEDIGE 213-CIJFER REEKS VAN (A[+5] + B[+42] - C[+0]) mod 10 ===")
for g in range(0, span, 5):
    grp = "".join(str(x) for x in comb[g:g+5])
    tag = "  <-- HEADER (0..29)" if g < 30 else ""
    print(f"  Groep {g//5:2d} (pos {g:3d}..{min(g+4,span-1):3d}): {grp}{tag}")

print("\n=== 2. STATISTIEK PER KOLOM BINNEN ELKE 5-CIJFERGROEP (vanaf groep 6, pos 30..212) ===")
for col in range(5):
    vals = [comb[k] for k in range(30, span) if k % 5 == col]
    cnt = [vals.count(d) for d in range(10)]
    exp = len(vals) / 10.0
    chi = sum((v - exp) ** 2 / exp for v in cnt)
    print(f"  Kolom {col} (n={len(vals):2d}): chi2={chi:6.2f} | dist 0..9 = {cnt}")

print("\n=== 3. ALLE F06- EN M14/952-BERICHTEN IN HET CORPUS ===")
for idx, (url, dig) in enumerate(raw):
    if "/f06/" in url.lower() or "/m14/952" in url.lower():
        d = dig.strip()
        print(f"  #{idx:4d} | len={len(d):4d} | start={d[:25]} | {url}")
