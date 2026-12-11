#!/usr/bin/env python3
"""
Stript Priyom call-ups, groepslengte-headers en null-berichten uit otp_clean.json,
ontdubbelt op echte payload en draait opnieuw de zuivere entropietest.
"""

from collections import Counter
import json
import math
import re

with open("otp_clean.json", "r", encoding="utf-8") as f:
    msgs = json.load(f)

clean_records = []
seen_payloads = set()

for m in msgs:
    groups = m["groups"]
    raw = m.get("raw", "")

    # 1. Sla duidelijke null-berichten of frequentietabellen over
    if "no message" in raw.lower() or "null" in raw.lower():
        continue

    # 2. Strip herhaalde call-up groepen aan het begin (bijv. 40122 40122 40122)
    idx = 0
    while idx + 1 < len(groups) and groups[idx] == groups[idx + 1]:
        idx += 1
    if idx > 0:
        idx += 1  # sla ook de laatste herhaling over

    # 3. Strip een eventuele groepslengte-indicator (bijv. 00035 of 00116)
    if idx < len(groups) and groups[idx].startswith("000") and int(groups[idx]) < 300:
        idx += 1

    payload = groups[idx:]

    # Verwijder herhaalde eindgroep (als laatste groep gelijk is aan de call-up of eindmarker)
    if len(payload) > 2 and payload[-1] == payload[-2]:
        payload = payload[:-1]

    if len(payload) < 10:
        continue

    # Eis dat niet meer dan 30% van de groepen met '00' begint (filtert resterende headers/tabellen)
    zero_pref = sum(1 for g in payload if g.startswith("00")) / len(payload)
    if zero_pref > 0.25:
        continue

    digits = "".join(payload)
    fp = digits[:40]
    if fp in seen_payloads:
        continue
    seen_payloads.add(fp)

    clean_records.append({
        "cat": m["cat"],
        "url": m["url"],
        "groups": payload,
        "digits": digits,
    })

all_digits = "".join(r["digits"] for r in clean_records)
N = len(all_digits)
print(f"Zuivere OTP-berichten : {len(clean_records)}")
print(f"Zuivere payload-cijfers: {N:,}")

counts = Counter(all_digits)
expected = N / 10.0
chi2 = sum(((counts[str(d)] - expected) ** 2) / expected for d in range(10))

print("\nZuivere cijferfrequentie (verwacht = 10.00%):")
for d in range(10):
    c = counts[str(d)]
    pct = (c / N) * 100
    print(f"  {d}: {c:7d} ({pct:6.3f}% | {pct - 10.0:+6.3f}%)")

digrams = Counter(all_digits[i:i+2] for i in range(N - 1))
exp_di = (N - 1) / 100.0
chi2_di = sum(((digrams[f"{a}{b}"] - exp_di) ** 2) / exp_di for a in range(10) for b in range(10))

vals = [int(ch) for ch in all_digits]
mean = sum(vals) / N
autocorr = sum((vals[i] - mean) * (vals[i + 1] - mean) for i in range(N - 1)) / sum((v - mean) ** 2 for v in vals)

print(f"\nZuivere Chi-kwadraat (1-gram): {chi2:.2f} (99%-grens = 21.67)")
print(f"Zuivere Chi-kwadraat (digram): {chi2_di:.2f} (99%-grens = 134.64)")
print(f"Zuivere Lag-1 autocorrelatie : {autocorr:+.6f}")

with open("otp_purified.json", "w", encoding="utf-8") as out:
    json.dump(clean_records, out)
print("\n[*] Opgeslagen in otp_purified.json")
