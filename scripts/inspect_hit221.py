#!/usr/bin/env python3
with open("data/corpus_flat.txt", encoding="utf-8", errors="replace") as f:
    raw_lines = [l.rstrip("\r\n").split("\t", 1) for l in f if "\t" in l]

ids = [811, 821, 875]
msgs = {}
for idx in ids:
    url, dig = raw_lines[idx]
    dig = dig.strip()
    msgs[idx] = (url, dig)
    cnt = [dig.count(str(d)) for d in range(10)]
    exp = len(dig) / 10.0
    chi_self = sum((c - exp) ** 2 / exp for c in cnt)
    dbl = sum(dig[i] == dig[i + 1] for i in range(len(dig) - 1)) / (len(dig) - 1)
    print(f"=== Bericht #{idx} ===")
    print(f"  URL     : {url}")
    print(f"  Lengte  : {len(dig)} cijfers ({len(dig)//5} groepen)")
    print(f"  chi_self: {chi_self:.2f} (ruis ~9) | dubbels: {dbl*100:.2f}% (verwacht 10.0%)")
    print(f"  Verdeling 0..9: {cnt}")
    print(f"  Start 30: {dig[:30]}")
    print(f"  Eind  20: {dig[-20:]}\n")

a = msgs[811][1][5:]
b = msgs[821][1][42:]
c = msgs[875][1][0:]
span = min(len(a), len(b), len(c))

comb = [(int(a[k]) + int(b[k]) - int(c[k])) % 10 for k in range(span)]
comb_cnt = [comb.count(d) for d in range(10)]
exp_c = span / 10.0
chi_comb = sum((x - exp_c) ** 2 / exp_c for x in comb_cnt)

print(f"=== TRIPLET COMBINATIE (A[+5] + B[+42] - C[+0]) mod 10 over {span} cijfers ===")
print(f"  chi_full = {chi_comb:.2f}")
for d in range(10):
    bar = "#" * comb_cnt[d]
    print(f"  cijfer {d}: {comb_cnt[d]:3d} ({comb_cnt[d]/span*100:5.1f}%) | {bar}")

print("\n  Eerste 120 cijfers van (A + B - C) mod 10 (in groepen van 5):")
s_comb = "".join(str(x) for x in comb[:120])
print("   ", " ".join(s_comb[i:i+5] for i in range(0, len(s_comb), 5)))

print("\n=== PAARSGEWIJZE CHECK (A-B, A-C, B-C op dezelfde offsets) ===")
for name, x, y in [("A[+5] - B[+42]", a, b), ("A[+5] - C[+0]", a, c), ("B[+42] - C[+0]", b, c)]:
    n = min(len(x), len(y))
    df = [(int(x[k]) - int(y[k])) % 10 for k in range(n)]
    cnt_p = [df.count(d) for d in range(10)]
    chi_p = sum((v - n / 10.0) ** 2 / (n / 10.0) for v in cnt_p)
    print(f"  {name:15s} (span={n}): chi2={chi_p:6.2f} | dist={cnt_p}")
