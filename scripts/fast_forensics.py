#!/usr/bin/env python3
import re
import json
from collections import Counter, defaultdict

def extract_net(url):
    m = re.search(r"number-stations/[^/]+/([^/\s]+)", url)
    return m.group(1).upper() if m else "UNK"

def load_msgs(path="data/corpus_flat.txt"):
    msgs = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for idx, line in enumerate(f):
            if "\t" not in line:
                continue
            url, dig = line.rstrip("\r\n").split("\t", 1)
            dig = dig.strip()
            if len(dig) < 20:
                continue
            msgs.append({
                "id": idx,
                "url": url,
                "net": extract_net(url),
                "digits": dig,
                "len": len(dig),
            })
    return msgs

def run_forensics(msgs):
    report = {"total_msgs": len(msgs)}

    # 1. HEADER & CHECKSUM FORENSICS (Groep 1 & Groep 2)
    sum_mod10_hits = 0
    len_match_hits = []
    g1_counter = Counter()
    for m in msgs:
        d = m["digits"]
        g1, g2 = d[:5], d[5:10]
        g1_counter[g1] += 1
        if len(g1) == 5 and g1.isdigit():
            if sum(int(x) for x in g1[:4]) % 10 == int(g1[4]):
                sum_mod10_hits += 1
        if len(g2) == 5 and g2.isdigit():
            val = int(g2)
            # Check of groep 2 het aantal groepen (len//5) of cijfers codeert
            if val in (m["len"], m["len"] // 5, (m["len"] - 5) // 5, (m["len"] - 10) // 5):
                len_match_hits.append({"id": m["id"], "net": m["net"], "g1": g1, "g2": g2, "len": m["len"]})

    report["header_checks"] = {
        "g1_sum_mod10_count": sum_mod10_hits,
        "g1_sum_mod10_expected": round(len(msgs) * 0.1, 1),
        "g2_length_matches": len_match_hits[:15],
        "g2_length_match_total": len(len_match_hits),
        "top_repeated_g1": g1_counter.most_common(12),
    }

    # 2. END-OF-MESSAGE PADDING SCAN (laatste 5 en 10 cijfers)
    tail5_repeats = []
    tail_last_digit = Counter()
    for m in msgs:
        t5 = m["digits"][-5:]
        tail_last_digit[t5[-1]] += 1
        if len(set(t5)) <= 2:
            tail5_repeats.append({"id": m["id"], "net": m["net"], "len": m["len"], "tail10": m["digits"][-10:]})

    report["padding_checks"] = {
        "low_entropy_tail5_count": len(tail5_repeats),
        "samples": tail5_repeats[:15],
        "last_digit_dist": dict(sorted(tail_last_digit.items())),
    }

    # 3. HUMAN BIAS & NUMPAD-TEST PER STATION
    numpad_pairs = {
        "12", "21", "23", "32", "45", "54", "56", "65", "78", "87", "89", "98",
        "14", "41", "25", "52", "36", "63", "47", "74", "58", "85", "69", "96", "02", "20"
    }
    by_net = defaultdict(list)
    for m in msgs:
        by_net[m["net"]].append(m["digits"])

    bias_stats = {}
    for net, seqs in sorted(by_net.items(), key=lambda x: -len(x[1])):
        total_pairs = 0
        doubles = 0
        triples = 0
        numpad = 0
        for s in seqs:
            # Sla de eerste 10 cijfers (onversleutelde header) over
            body = s[10:]
            for i in range(len(body) - 1):
                total_pairs += 1
                if body[i] == body[i + 1]:
                    doubles += 1
                if body[i:i+2] in numpad_pairs:
                    numpad += 1
                if i < len(body) - 2 and body[i] == body[i + 1] == body[i + 2]:
                    triples += 1
        if total_pairs > 500:
            dbl_pct = (doubles / total_pairs) * 100
            num_pct = (numpad / total_pairs) * 100
            # Verwacht: doubles = 10.00%, triples = 1.00%, numpad = 26/100 = 26.00%
            z_dbl = (doubles - 0.10 * total_pairs) / ((total_pairs * 0.10 * 0.90) ** 0.5)
            bias_stats[net] = {
                "msgs": len(seqs),
                "body_pairs": total_pairs,
                "double_pct": round(dbl_pct, 3),
                "z_double": round(z_dbl, 2),
                "triple_pct": round((triples / total_pairs) * 100, 3),
                "numpad_adj_pct": round(num_pct, 3),
            }
    report["human_bias"] = bias_stats

    # 4. DEEP-DIVE OP 48290 (M01 #76 vs M14 #846) & URL-LABELS
    m48290 = [m for m in msgs if m["digits"].startswith("48290")]
    report["deep_dive_48290"] = [
        {
            "id": m["id"],
            "net": m["net"],
            "url": m["url"],
            "len": m["len"],
            "head30": m["digits"][:30],
            "tail20": m["digits"][-20:],
        }
        for m in m48290
    ]
    report["sample_urls"] = [m["url"] for m in msgs[:8]]

    # 5. CROSS-NET EXACT LENGTH & GROUP CLUSTERS
    by_len = defaultdict(list)
    for m in msgs:
        by_len[m["len"]].append(m)
    cross_clusters = []
    for length, group in sorted(by_len.items()):
        nets_in_group = set(x["net"] for x in group)
        if len(nets_in_group) >= 3 and length >= 150:
            cross_clusters.append({
                "len": length,
                "count": len(group),
                "nets": dict(Counter(x["net"] for x in group)),
                "examples": [f"{x['net']}#{x['id']}:{x['digits'][:10]}" for x in group[:6]],
            })
    cross_clusters.sort(key=lambda x: -x["count"])
    report["cross_net_length_clusters"] = cross_clusters[:15]

    return report

def main():
    msgs = load_msgs("data/corpus_flat.txt")
    rep = run_forensics(msgs)
    with open("data/forensics_report.json", "w", encoding="utf-8") as f:
        json.dump(rep, f, indent=2, ensure_ascii=False)

    lines = []
    lines.append("=== PRIYOM FAST FORENSICS RAPPORT (STRATEGIE 1 t/m 5) ===")
    lines.append(f"Geanalyseerde berichten: {rep['total_msgs']}\n")

    hc = rep["header_checks"]
    lines.append("[1] HEADER & CHECKSUM ANALYSE")
    lines.append(f"  - Groep 1 som mod 10 == 5e cijfer: {hc['g1_sum_mod10_count']}x (verwacht bij toeval: {hc['g1_sum_mod10_expected']})")
    lines.append(f"  - Groep 2 codeert berichtlengte/groepen: {hc['g2_length_match_total']}x (verwacht ~0.4x)")
    for item in hc["g2_length_matches"][:5]:
        lines.append(f"      * {item['net']} #{item['id']} | g1={item['g1']} g2={item['g2']} | len={item['len']}")

    pc = rep["padding_checks"]
    lines.append("\n[2] END-OF-MESSAGE PADDING ANALYSE")
    lines.append(f"  - Berichten met <=2 unieke cijfers in laatste 5 posities: {pc['low_entropy_tail5_count']}x")
    for item in pc["samples"][:5]:
        lines.append(f"      * {item['net']} #{item['id']} (len={item['len']}) | tail10={item['tail10']}")

    lines.append("\n[3] HUMAN BIAS & NUMPAD-TEST (body na eerste 10 cijfers; verwacht: dubbel=10.00%, numpad=26.00%)")
    for net, st in rep["human_bias"].items():
        lines.append(f"  - {net:5s} ({st['msgs']:3d} ber.): dubbel={st['double_pct']:6.3f}% (z={st['z_double']:+5.2f}) | triple={st['triple_pct']:5.3f}% | numpad={st['numpad_adj_pct']:6.3f}%")

    lines.append("\n[4] DEEP-DIVE STARTGROEP 48290 & URL-STRUCTUUR")
    for item in rep["deep_dive_48290"]:
        lines.append(f"  - {item['net']} #{item['id']} (len={item['len']}) | URL: {item['url']}")
        lines.append(f"      head30: {item['head30']} | tail20: {item['tail20']}")

    lines.append("\n[5] CROSS-NET LENGTECLUSTERS (identieke lengte over >=3 stations)")
    for cl in rep["cross_net_length_clusters"][:8]:
        lines.append(f"  - Lengte {cl['len']:3d}c ({cl['count']:2d}x): {cl['nets']} | vb: {', '.join(cl['examples'][:4])}")

    txt = "\n".join(lines)
    with open("notes/forensics_report.txt", "w", encoding="utf-8") as f:
        f.write(txt + "\n")
    print(txt)

if __name__ == "__main__":
    main()
