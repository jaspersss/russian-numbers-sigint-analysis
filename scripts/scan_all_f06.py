#!/usr/bin/env python3
import numpy as np

with open("data/corpus_flat.txt", encoding="utf-8", errors="replace") as f:
    raw = [l.rstrip("\r\n").split("\t", 1) for l in f if "\t" in l]

m14, f06 = [], []
for idx, (url, dig) in enumerate(raw):
    d = dig.strip()
    if len(d) < 50:
        continue
    arr = np.frombuffer(d.encode("ascii"), dtype=np.uint8) - 48
    if "/m14/" in url.lower():
        m14.append((idx, url, arr))
    elif "/f06/" in url.lower():
        f06.append((idx, url, arr))

print(f"Geladen: {len(m14)} M14-berichten en {len(f06)} F06-berichten.\n")

def scan_f06_target(f_idx, f_url, f_arr):
    if len(f_arr) < 130:
        return
    slices = []
    for m_idx, _, m_arr in m14:
        max_o = min(56, len(m_arr) - 100)
        for o in range(max_o):
            slices.append((m_idx, o, m_arr[o:]))

    span_test = min(len(f_arr), 180)
    cols012 = [p for p in range(30, span_test) if (p % 5) in (0, 1, 2)]
    c_sub = f_arr[cols012].astype(np.int16)

    valid = [(mid, off, sl[:span_test][cols012].astype(np.int16)) for mid, off, sl in slices if len(sl) >= span_test]
    if not valid:
        return
    mat = np.stack([v[2] for v in valid], axis=0)
    M = len(cols012)
    thresh = int(M * 0.72)
    hits = []

    for i in range(len(valid) - 1):
        diff = (mat[i + 1:] + mat[i] - c_sub) % 10
        in_0123 = np.sum(diff <= 3, axis=1)
        matches = np.where(in_0123 >= thresh)[0]
        for m in matches:
            j = i + 1 + int(m)
            mid_a, off_a, _ = valid[i]
            mid_b, off_b, _ = valid[j]
            if mid_a != mid_b:
                hits.append((int(in_0123[m]), M, mid_a, off_a, mid_b, off_b))

    hits.sort(reverse=True)
    sched = f_url.split("/f06/")[1]
    print(f"F06 #{f_idx} (len={len(f_arr):4d}, {sched}): {len(hits)} treffers")
    for sc, tot, ma, oa, mb, ob in hits[:5]:
        print(f"   -> {sc}/{tot} ({sc/tot*100:.1f}%) in {{0..3}} | A=#{ma}@+{oa} + B=#{mb}@+{ob}")

for f_idx, f_url, f_arr in f06:
    scan_f06_target(f_idx, f_url, f_arr)
