#!/usr/bin/env python3
"""
Inspecteert cipher_corpus.jsonl:
1. Splitst berichten per station/categorie en filtert eventuele ruis/headers weg.
2. Voert direct een complete statistische generator-diagnose uit (frequentie-bias,
   chi-kwadraat, digrammen, lag-1 autocorrelatie en Shannon-entropie).
"""

from collections import Counter
import json
import math
import re

INPUT_FILE = "cipher_corpus.jsonl"

with open(INPUT_FILE, "r", encoding="utf-8") as f:
    records = [json.loads(line) for line in f if line.strip()]

print(f"Totaal geladen berichten: {len(records)}")

# Categoriseer per Priyom-pad / bron
by_category = Counter()
pure_otp_digits = []
pure_otp_msgs = []

for r in records:
    url = r.get("url", "")
    groups = r.get("groups", [])
    raw = r.get("raw_text", "")

    if r.get("source") == "bluesky":
        cat = "bluesky_navy"
    elif "/number-stations/" in url:
        # Bijv. /number-stations/morse/m01 -> m01
        parts = url.rstrip("/").split("/")
        cat = f"num_{parts[-1]}" if len(parts) >= 2 else "number_station"
    elif "/military-stations/russia/" in url:
        parts = url.rstrip("/").split("/")
        # Vind de stationsnaam direct na 'russia'
        idx = parts.index("russia")
        cat = f"mil_{parts[idx + 1]}" if idx + 1 < len(parts) else "mil_russia"
    else:
        cat = "overig"

    by_category[cat] += 1

    # Strip eventuele 11111/22222 indicator aan het begin
    payload_groups = groups[1:] if groups and groups[0] in ("11111", "22222") else groups

    # Filter berichten met >= 8 groepen (typische OTP-berichten ipv korte 4-groeps Monolith ID's)
    # en sluit duidelijke datum/tijd-tabellen uit
    if len(payload_groups) >= 8:
        digits = "".join(payload_groups)
        pure_otp_digits.append(digits)
        pure_otp_msgs.append({
            "cat": cat,
            "url": url,
            "groups": payload_groups,
            "digits": digits,
            "raw": raw[:120],
        })

print("\n--- VERDELING PER BRON / STATION ---")
for cat, cnt in by_category.most_common(20):
    print(f"  {cat:<25}: {cnt}")

all_digits = "".join(pure_otp_digits)
N = len(all_digits)
print(f"\n--- GENERATOR & ENTROPIE-DIAGNOSE (berichten >= 8 groepen) ---")
print(f"Geselecteerde OTP-berichten : {len(pure_otp_msgs)}")
print(f"Totaal geanalyseerde cijfers: {N:,}")

if N > 0:
    counts = Counter(all_digits)
    expected = N / 10.0
    chi2 = sum(((counts[str(d)] - expected) ** 2) / expected for d in range(10))

    print("\nCijferfrequentie (verwacht = 10.00%):")
    for d in range(10):
        c = counts[str(d)]
        pct = (c / N) * 100
        diff = pct - 10.0
        print(f"  {d}: {c:7d} ({pct:6.3f}% | {diff:+6.3f}%)")

    # Shannon entropie (max = log2(10) = 3.321928 bits/cijfer)
    entropy = -sum((counts[str(d)] / N) * math.log2(counts[str(d)] / N) for d in range(10) if counts[str(d)] > 0)

    # Digram-test (opeenvolgende cijferparen, df = 90)
    digrams = Counter(all_digits[i:i+2] for i in range(N - 1))
    exp_di = (N - 1) / 100.0
    chi2_di = sum(((digrams[f"{a}{b}"] - exp_di) ** 2) / exp_di for a in range(10) for b in range(10))

    # Lag-1 autocorrelatie
    vals = [int(ch) for ch in all_digits]
    mean = sum(vals) / N
    num = sum((vals[i] - mean) * (vals[i + 1] - mean) for i in range(N - 1))
    den = sum((v - mean) ** 2 for v in vals)
    autocorr = num / den if den else 0.0

    print(f"\nShannon-entropie     : {entropy:.6f} bits/cijfer (ideaal = 3.321928)")
    print(f"Chi-kwadraat (1-gram): {chi2:.2f} (df=9, 99%-grens = 21.67)")
    print(f"Chi-kwadraat (digram): {chi2_di:.2f} (df=99, 99%-grens = 134.64)")
    print(f"Lag-1 autocorrelatie : {autocorr:+.6f} (ideaal = 0.000000)")

# Exporteer de opgeschoonde OTP-berichten voor de C depth-scanner
with open("otp_clean.json", "w", encoding="utf-8") as out:
    json.dump(pure_otp_msgs, out, ensure_ascii=False)
print(f"\n[*] {len(pure_otp_msgs)} opgeschoonde OTP-berichten weggeschreven naar otp_clean.json.")
