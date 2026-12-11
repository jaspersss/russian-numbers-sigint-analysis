#!/usr/bin/env python3
import re
import os
import html
import subprocess
from collections import Counter, defaultdict
from datetime import datetime

def parse_url_meta(url):
    m_net = re.search(r"number-stations/[^/]+/([^/\s]+)", url)
    net = m_net.group(1).upper() if m_net else "UNK"

    dt = None
    m_full = re.search(r"(20\d{2}|19\d{2})[-/_](\d{2})[-/_](\d{2})", url)
    if m_full:
        try:
            dt = datetime(int(m_full.group(1)), int(m_full.group(2)), int(m_full.group(3)))
        except ValueError:
            dt = None
    if dt is None:
        m_ym = re.search(r"(20\d{2}|19\d{2})[-/_](\d{2})", url)
        if m_ym:
            try:
                dt = datetime(int(m_ym.group(1)), int(m_ym.group(2)), 15)
            except ValueError:
                dt = None
    return net, dt

def load_corpus(path="data/corpus_flat.txt"):
    records = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for idx, line in enumerate(f):
            if "\t" not in line:
                continue
            url, digits = line.rstrip("\r\n").split("\t", 1)
            digits = digits.strip()
            if len(digits) < 20:
                continue
            net, dt = parse_url_meta(url)
            records.append({
                "id": idx,
                "url": url,
                "net": net,
                "dt": dt,
                "ym": dt.strftime("%Y-%m") if dt else "Onbekend",
                "len": len(digits),
                "g1": digits[:5],
                "g2": digits[5:10],
                "head10": digits[:10],
            })
    return records

def build_svg_timeline(records):
    dated = [r for r in records if r["dt"] is not None]
    if not dated:
        return "<p class='muted'>Geen volledige datums in de URL-labels aangetroffen.</p>"

    nets = sorted(Counter(r["net"] for r in dated).keys())
    colors = ["#38bdf8", "#f472b6", "#34d399", "#fbbf24", "#a78bfa", "#fb7185", "#94a3b8"]
    net_color = {n: colors[i % len(colors)] for i, n in enumerate(nets)}

    buckets = sorted(set(r["dt"].strftime("%Y-%m") for r in dated))
    counts = defaultdict(Counter)
    for r in dated:
        counts[r["dt"].strftime("%Y-%m")][r["net"]] += 1

    max_total = max(sum(counts[b].values()) for b in buckets) or 1
    w, h, pad_l, pad_b, pad_t = 960, 260, 45, 45, 20
    plot_w = w - pad_l - 20
    plot_h = h - pad_b - pad_t
    bar_w = max(2.0, (plot_w / max(len(buckets), 1)) * 0.8)
    step = plot_w / max(len(buckets), 1)

    svg = [f'<svg viewBox="0 0 {w} {h}" class="chart">']
    for frac in (0.25, 0.5, 0.75, 1.0):
        y = pad_t + plot_h * (1 - frac)
        val = int(round(max_total * frac))
        svg.append(f'<line x1="{pad_l}" y1="{y:.1f}" x2="{w-20}" y2="{y:.1f}" stroke="#1e293b" stroke-dasharray="3,3"/>')
        svg.append(f'<text x="{pad_l-6}" y="{y+4:.1f}" fill="#64748b" font-size="10" text-anchor="end">{val}</text>')

    label_every = max(1, len(buckets) // 14)
    for i, b in enumerate(buckets):
        x = pad_l + i * step
        y_cursor = pad_t + plot_h
        for n in nets:
            c = counts[b][n]
            if c == 0:
                continue
            bh = (c / max_total) * plot_h
            y_cursor -= bh
            svg.append(
                f'<rect x="{x:.1f}" y="{y_cursor:.1f}" width="{bar_w:.1f}" height="{bh:.1f}" fill="{net_color[n]}">'
                f'<title>{b} | {n}: {c} berichten</title></rect>'
            )
        if i % label_every == 0:
            svg.append(f'<text x="{x + bar_w/2:.1f}" y="{h-18}" fill="#94a3b8" font-size="10" text-anchor="middle">{b}</text>')

    svg.append("</svg>")
    legend = "".join(
        f'<span class="leg"><i style="background:{net_color[n]}"></i>{html.escape(n)} ({sum(1 for r in dated if r["net"]==n)})</span>'
        for n in nets
    )
    return f'<div class="legend">{legend}</div>' + "".join(svg)

def build_svg_lengths(records):
    bins = defaultdict(int)
    for r in records:
        b = min((r["len"] // 25) * 25, 800)
        bins[b] += 1
    keys = list(range(0, 825, 25))
    max_v = max(bins.values()) or 1
    w, h, pad_l, pad_b, pad_t = 960, 220, 45, 40, 18
    plot_w, plot_h = w - pad_l - 20, h - pad_b - pad_t
    step = plot_w / len(keys)

    svg = [f'<svg viewBox="0 0 {w} {h}" class="chart">']
    for i, k in enumerate(keys):
        v = bins[k]
        bh = (v / max_v) * plot_h
        x = pad_l + i * step + 2
        y = pad_t + plot_h - bh
        lbl = f"{k}+" if k == 800 else f"{k}-{k+24}"
        svg.append(
            f'<rect x="{x:.1f}" y="{y:.1f}" width="{max(2, step-4):.1f}" height="{bh:.1f}" rx="2" fill="#38bdf8">'
            f'<title>Lengte {lbl} cijfers: {v} berichten</title></rect>'
        )
        if i % 2 == 0:
            svg.append(f'<text x="{x + step/2:.1f}" y="{h-16}" fill="#94a3b8" font-size="10" text-anchor="middle">{k}</text>')
    svg.append("</svg>")
    return "".join(svg)

def find_cross_station_twins(records):
    dated = [r for r in records if r["dt"] is not None]
    dated.sort(key=lambda r: r["dt"])
    twins = []
    for i in range(len(dated)):
        for j in range(i + 1, len(dated)):
            dt_days = abs((dated[j]["dt"] - dated[i]["dt"]).days)
            if dt_days > 3:
                break
            if dated[i]["net"] == dated[j]["net"]:
                continue
            d_len = abs(dated[i]["len"] - dated[j]["len"])
            if d_len <= 5:
                twins.append((dt_days, d_len, dated[i], dated[j]))
    twins.sort(key=lambda x: (x[0], x[1], -x[2]["len"]))
    return twins

def main():
    records = load_corpus("data/corpus_flat.txt")
    nets = Counter(r["net"] for r in records)
    lengths = sorted(r["len"] for r in records)
    med_len = lengths[len(lengths) // 2] if lengths else 0

    g1_groups = defaultdict(list)
    for r in records:
        g1_groups[r["g1"]].append(r)
    repeated_g1 = sorted([(k, v) for k, v in g1_groups.items() if len(v) > 1], key=lambda x: -len(x[1]))

    twins = find_cross_station_twins(records)

    twin_rows = "\n".join(
        f"<tr><td>{dt} d</td><td>±{dl}</td><td><b>{html.escape(a['net'])}</b> (#{a['id']}, {a['len']}c)</td>"
        f"<td><b>{html.escape(b['net'])}</b> (#{b['id']}, {b['len']}c)</td>"
        f"<td>{a['ym']}</td><td class='mono'>{a['g1']} / {b['g1']}</td></tr>"
        for dt, dl, a, b in twins[:30]
    ) or "<tr><td colspan='6' class='muted'>Geen cross-station paren binnen 3 dagen met gelijke lengte gevonden.</td></tr>"

    g1_rows = "\n".join(
        f"<tr><td class='mono'><b>{g}</b></td><td>{len(items)}x</td>"
        f"<td>{', '.join("{net} (#{id}, {ym})".format(**x) for x in items[:6])}</td></tr>"
        for g, items in repeated_g1[:25]
    ) or "<tr><td colspan='3' class='muted'>Geen herhaalde 5-cijferige startgroepen gevonden.</td></tr>"

    page = f"""<!doctype html>
<html lang="nl">
<head>
<meta charset="utf-8">
<title>Priyom SIGINT Traffic & Metadata Dashboard</title>
<style>
  body {{ font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", sans-serif; background: #0b1120; color: #e2e8f0; margin: 0; padding: 28px; }}
  h1 {{ font-size: 22px; margin: 0 0 6px; color: #f8fafc; }}
  p.sub {{ color: #94a3b8; margin: 0 0 22px; font-size: 14px; }}
  .grid {{ display: grid; grid-template-columns: repeat(5, 1fr); gap: 14px; margin-bottom: 22px; }}
  .kpi {{ background: #111827; border: 1px solid #1e293b; border-radius: 10px; padding: 14px 16px; }}
  .kpi .lbl {{ font-size: 11px; text-transform: uppercase; color: #94a3b8; letter-spacing: .05em; }}
  .kpi .val {{ font-size: 24px; font-weight: 700; color: #38bdf8; margin-top: 4px; }}
  .card {{ background: #111827; border: 1px solid #1e293b; border-radius: 10px; padding: 18px; margin-bottom: 20px; }}
  .card h2 {{ font-size: 15px; margin: 0 0 12px; color: #f1f5f9; }}
  .legend {{ display: flex; flex-wrap: wrap; gap: 14px; margin-bottom: 10px; font-size: 12px; color: #cbd5e1; }}
  .leg i {{ display: inline-block; width: 10px; height: 10px; border-radius: 2px; margin-right: 6px; }}
  svg.chart {{ width: 100%; height: auto; display: block; }}
  table {{ width: 100%; border-collapse: collapse; font-size: 13px; }}
  th, td {{ text-align: left; padding: 8px 10px; border-bottom: 1px solid #1e293b; }}
  th {{ color: #94a3b8; font-weight: 600; font-size: 11px; text-transform: uppercase; }}
  .mono {{ font-family: ui-monospace, SFMono-Regular, Menlo, monospace; color: #34d399; }}
  .muted {{ color: #64748b; }}
</style>
</head>
<body>
  <h1>Priyom OTP Corpus — SIGINT Verkeers- &amp; Metadata-Analyse</h1>
  <p class="sub">Analyse van {len(records)} berichten over {len(nets)} stations ({', '.join(f'{k}: {v}' for k, v in nets.most_common())})</p>

  <div class="grid">
    <div class="kpi"><div class="lbl">Totaal Berichten</div><div class="val">{len(records)}</div></div>
    <div class="kpi"><div class="lbl">Actieve Stations</div><div class="val">{len(nets)}</div></div>
    <div class="kpi"><div class="lbl">Mediaan Lengte</div><div class="val">{med_len} c</div></div>
    <div class="kpi"><div class="lbl">Cross-Net Tweelingen</div><div class="val">{len(twins)}</div></div>
    <div class="kpi"><div class="lbl">Herhaalde Startgroep</div><div class="val">{len(repeated_g1)}</div></div>
  </div>

  <div class="card">
    <h2>1. Zendactiviteit per Maand &amp; Netwerk (hover op staven voor aantallen)</h2>
    {build_svg_timeline(records)}
  </div>

  <div class="card">
    <h2>2. Verdeling van Berichtlengtes (aantal cijfers per bericht)</h2>
    {build_svg_lengths(records)}
  </div>

  <div class="card">
    <h2>3. Cross-Station Tweelingen (verschillende zenders, Δt ≤ 3 dagen, gelijke lengte ±5 cijfers)</h2>
    <table>
      <thead><tr><th>Tijdverschil</th><th>Δ Lengte</th><th>Zender A</th><th>Zender B</th><th>Periode</th><th>Startgroepen</th></tr></thead>
      <tbody>{twin_rows}</tbody>
    </table>
  </div>

  <div class="card">
    <h2>4. Herhaalde Eerste 5-Cijfergroep (mogelijke Key-ID / Pagina-indicator)</h2>
    <table>
      <thead><tr><th>5-Cijfergroep</th><th>Aantal</th><th>Berichten</th></tr></thead>
      <tbody>{g1_rows}</tbody>
    </table>
  </div>
</body>
</html>"""

    out_path = os.path.abspath("priyom_dashboard.html")
    with open(out_path, "w", encoding="utf-8") as f:
        f.write(page)
    print(f"[+] Dashboard opgeslagen: {out_path}")
    subprocess.run(["open", out_path], check=False)

if __name__ == "__main__":
    main()
