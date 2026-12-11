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
            if len(d) < 50 or "/f06/" not in url.lower():
                continue
            sched = url.rstrip("/").split("/")[-1]
            out.append({
                "src": src_name,
                "id": idx,
                "sched": sched,
                "url": url,
                "s": d,
                "d": [int(c) for c in d if c.isdigit()],
            })
    return out

def analyze_msg(m):
    body = m["d"][20:] if len(m["d"]) >= 60 else m["d"]
    n = len(body)
    cnt = [body.count(k) for k in range(10)]
    exp = n / 10.0
    chi2 = sum((c - exp) ** 2 / exp for c in cnt) if exp > 0 else 0.0
    missing = [k for k in range(10) if cnt[k] == 0]
    same = sum(1 for i in range(1, n) if body[i] == body[i - 1])
    dbl_pct = 100.0 * same / (n - 1) if n > 1 else 0.0
    grps = ["".join(str(x) for x in body[i:i+5]) for i in range(0, n - 4, 5)]
    dup_grps = len(grps) - len(set(grps))
    return {
        "n": n, "cnt": cnt, "chi2": chi2, "missing": missing,
        "dbl_pct": dbl_pct, "dup_grps": dup_grps, "n_grps": len(grps),
    }

msgs = load_f06("data/corpus_flat.txt", "orig") + load_f06("data/extra_m14_f06.txt", "extra")
print(f"Geladen: {len(msgs)} F06-berichten (read-only).\n")

flagged = {"10064", "20218", "30132", "70048"}
results = [(m, analyze_msg(m)) for m in msgs]

print("=== 1. AUDIT VAN DE 4 GEMARKEERDE SCHEDULES (10064, 20218, 30132, 70048) ===")
for m, st in results:
    if m["sched"] in flagged:
        miss_s = ",".join(map(str, st["missing"])) if st["missing"] else "-"
        print(f"  {m['src']}#{m['id']:3d} | f06/{m['sched']:5s} | body={st['n']:4d} | chi2={st['chi2']:6.1f} | dbl={st['dbl_pct']:4.1f}% | dupGrp={st['dup_grps']:2d}/{st['n_grps']:3d} | mist=[{miss_s}]")
        print(f"         dist 0..9 = {st['cnt']}")
        if st["missing"] or st["chi2"] >= 30.0:
            sample = m["s"][:60]
            print(f"         start 60  = {' '.join(sample[i:i+5] for i in range(0, len(sample), 5))}")

print("\n=== 2. ALLE F06-ANOMALIEËN (ONTBREKEND CIJFER BIJ body>=100, CHI2>=35, OF DBL<6%) ===")
anoms = [
    (st["chi2"], m, st) for m, st in results
    if (st["n"] >= 100 and st["missing"]) or st["chi2"] >= 35.0 or (st["n"] >= 150 and st["dbl_pct"] < 6.0)
]
anoms.sort(key=lambda x: x[0], reverse=True)
print(f"  Gevonden anomalieën in volledig F06-corpus: {len(anoms)}")
for chi, m, st in anoms[:25]:
    miss_s = ",".join(map(str, st["missing"])) if st["missing"] else "-"
    print(f"  {m['src']}#{m['id']:3d} | f06/{m['sched']:9s} | body={st['n']:4d} | chi2={chi:6.1f} | dbl={st['dbl_pct']:4.1f}% | mist=[{miss_s}] | dist={st['cnt']}")

print("\n=== 3. KOLOM-TEST OP TOP-5 ANOMALIEËN (ALLE 5 KOLOMMEN OF KOLOM-SPECIFIEK?) ===")
for chi, m, st in anoms[:5]:
    body = m["d"][20:] if len(m["d"]) >= 60 else m["d"]
    print(f"  {m['src']}#{m['id']} (f06/{m['sched']}, body={st['n']}, chi2={chi:.1f}):")
    for col in range(5):
        cv = body[col::5]
        print(f"    Kolom {col}: {[cv.count(k) for k in range(10)]}")
