#!/usr/bin/env python3
from collections import Counter
import json

with open("otp_purified.json", "r", encoding="utf-8") as f:
    msgs = json.load(f)

strict_msgs = []
for m in msgs:
    groups = m["groups"]
    # Filter Priyom-pagina's met datum/tijd-overzichten of frequentie-indexen
    url = m.get("url", "")
    if any(k in url for k in ("-z", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday", "weekdays")):
        # Alleen meenemen als er geen lage tijd/datum-groepen (xx000, 0xxxx) domineren
        if sum(1 for g in groups if g.endswith("00") or g.startswith("00")) > 2:
            continue
    # Verwijder eventuele resterende call-up groep aan het begin of eind als die niet-uniform is
    if groups[0].startswith("00") or groups[-1].startswith("00"):
        continue
    if len(groups) >= 15:
        strict_msgs.append(m)

all_digits = "".join(r["digits"] for r in strict_msgs)
N = len(all_digits)
counts = Counter(all_digits)
expected = N / 10.0
chi2 = sum(((counts[str(d)] - expected) ** 2) / expected for d in range(10))

print(f"Strikte OTP-berichten : {len(strict_msgs)}")
print(f"Strikte payload-cijfers: {N:,}")
print(f"Strikte Chi-kwadraat  : {chi2:.2f} (99%-grens = 21.67)")
for d in range(10):
    c = counts[str(d)]
    print(f"  {d}: {c:7d} ({(c/N)*100:6.3f}% | {(c/N)*100 - 10.0:+6.3f}%)")

with open("otp_strict.json", "w", encoding="utf-8") as out:
    json.dump(strict_msgs, out)
