#!/usr/bin/env python3
"""Fetch S06, F01, and M14 fake-messages from Priyom.org and build data/extra_s06_f01.txt, data/s06_f01_metadata.tsv, and data/m14_fake_samples.txt."""

import os
import re
import time
import urllib.request
from datetime import datetime
from html.parser import HTMLParser

CACHE_DIR = "/tmp/priyom_cache"
CORPUS_PATH = os.path.expanduser("~/Downloads/russen/corpus_flat.txt")
EXTRA_M14_F06_PATH = os.path.expanduser("~/Downloads/russen/extra_m14_f06.txt")

OUT_EXTRA = os.path.expanduser("~/Downloads/russen/extra_s06_f01.txt")
OUT_META = os.path.expanduser("~/Downloads/russen/s06_f01_metadata.tsv")
OUT_FAKE = os.path.expanduser("~/Downloads/russen/m14_fake_samples.txt")

MONTHS = ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"]


class TableParser(HTMLParser):
    def __init__(self):
        super().__init__()
        self.tables = []
        self.in_table = False
        self.in_row = False
        self.in_cell = False
        self.cur_table = []
        self.cur_row = []
        self.cur_cell = []
        self.cur_colspan = 1

    def handle_starttag(self, tag, attrs):
        attr_dict = dict(attrs)
        if tag == "table":
            self.in_table = True
            self.cur_table = []
        elif tag == "tr" and self.in_table:
            self.in_row = True
            self.cur_row = []
        elif tag in ("td", "th") and self.in_row:
            self.in_cell = True
            self.cur_cell = []
            try:
                self.cur_colspan = int(attr_dict.get("colspan", 1))
            except ValueError:
                self.cur_colspan = 1

    def handle_endtag(self, tag):
        if tag == "table" and self.in_table:
            self.tables.append(self.cur_table)
            self.in_table = False
        elif tag == "tr" and self.in_row:
            self.cur_table.append(self.cur_row)
            self.in_row = False
        elif tag in ("td", "th") and self.in_cell:
            txt = re.sub(r"\s+", " ", "".join(self.cur_cell)).strip()
            for _ in range(self.cur_colspan):
                self.cur_row.append(txt)
            self.in_cell = False

    def handle_data(self, data):
        if self.in_cell:
            self.cur_cell.append(data)


def fetch_cached(url):
    fn = os.path.join(
        CACHE_DIR, url.replace("https://priyom.org/", "").replace("/", "_") + ".html"
    )
    if os.path.exists(fn):
        with open(fn, encoding="utf-8") as f:
            return f.read()
    req = urllib.request.Request(
        url, headers={"User-Agent": "ResearchBot/1.0 (historical SIGINT archive study)"}
    )
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            data = r.read().decode("utf-8", errors="replace")
        with open(fn, "w", encoding="utf-8") as f:
            f.write(data)
        time.sleep(0.55)
        return data
    except Exception as e:
        print(f"WARN: failed {url}: {e}")
        return ""


def parse_date(date_str):
    date_str = date_str.strip()
    for fmt in ("%B %d, %Y", "%b %d, %Y", "%Y-%m-%d", "%d %B %Y", "%d.%m.%Y"):
        try:
            dt = datetime.strptime(date_str, fmt)
            return dt.strftime("%Y-%m-%d"), dt.month
        except ValueError:
            pass
    return date_str, None


def parse_schedule_table(table):
    if not table or len(table) < 2:
        return []
    header = [h.lower() for h in table[0]]
    if "utc" not in header:
        return []
    utc_idx = header.index("utc")
    month_indices = {i: header.index(m) for i, m in enumerate(MONTHS, 1) if m in header}
    slots = []
    for row in table[1:]:
        utc_val = ""
        offset = 0
        if len(row) > utc_idx and re.match(r"^\d{1,2}:\d{2}", row[utc_idx]):
            utc_val = row[utc_idx]
            offset = 0
        elif row and re.match(r"^\d{1,2}:\d{2}", row[0]):
            utc_val = row[0]
            offset = -utc_idx
        else:
            continue
        freqs = {}
        for m_i, col_idx in month_indices.items():
            adj = col_idx + offset
            if 0 <= adj < len(row) and row[adj]:
                freqs[m_i] = row[adj]
        slots.append({"utc": utc_val, "freqs_by_month": freqs})
    return slots


def main():
    os.makedirs(CACHE_DIR, exist_ok=True)
    existing_digits = []
    for path in (CORPUS_PATH, EXTRA_M14_F06_PATH):
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                for l in f:
                    if "\t" in l:
                        existing_digits.append(l.split("\t", 1)[1].strip())
    existing_set = set(existing_digits)

    urls = []
    for idx_url, pat in [
        ("https://priyom.org/number-stations/slavic/s06", r"/number-stations/slavic/s06/[a-zA-Z0-9_-]+"),
        ("https://priyom.org/number-stations/digital/f01", r"/number-stations/digital/f01/[a-zA-Z0-9_-]+"),
    ]:
        html = fetch_cached(idx_url)
        for m in sorted(set(re.findall(pat, html))):
            urls.append("https://priyom.org" + m)

    seen_new = set()
    extra_rows = []
    meta_rows = []

    for url in urls:
        if url.endswith("/protocol"):
            fetch_cached(url)
            continue
        html = fetch_cached(url)
        if not html:
            continue
        p = TableParser()
        p.feed(html)

        parts = url.rstrip("/").split("/")
        net = parts[-2].upper()
        schedule = parts[-1]

        slots = []
        for t in p.tables:
            if t and "utc" in [c.lower() for c in t[0]]:
                slots.extend(parse_schedule_table(t))

        for t in p.tables:
            if not t:
                continue
            hdr = [c.lower() for c in t[0]]
            if "date" in hdr and "message" in hdr:
                d_idx = hdr.index("date")
                m_idx = hdr.index("message")
                for row in t[1:]:
                    if len(row) <= max(d_idx, m_idx):
                        continue
                    digs = re.sub(r"\D", "", row[m_idx])
                    if len(digs) < 50:
                        continue
                    if digs in existing_set or digs in seen_new:
                        continue
                    if any(digs in ex or ex in digs for ex in existing_digits if len(ex) >= 50):
                        continue
                    seen_new.add(digs)
                    idx = len(extra_rows)
                    extra_rows.append(f"{url}\t{digs}\n")

                    date_utc, m_num = parse_date(row[d_idx])
                    time_utc = "/".join(dict.fromkeys(s["utc"] for s in slots)) if slots else ""
                    freqs = [s["freqs_by_month"][m_num] for s in slots if m_num and m_num in s["freqs_by_month"]]
                    freq_khz = "/".join(dict.fromkeys(freqs)) if freqs else ""
                    meta_rows.append(f"{idx}\t{net}\t{schedule}\t{date_utc}\t{time_utc}\t{freq_khz}\t{url}\t{digs}\n")

    with open(OUT_EXTRA, "w", encoding="utf-8") as f:
        f.writelines(extra_rows)
    with open(OUT_META, "w", encoding="utf-8") as f:
        f.write("idx\tnet\tschedule\tdate_utc\ttime_utc\tfreq_khz\turl\tdigits\n")
        f.writelines(meta_rows)

    # Task 2: m14/fake-messages
    fake_url = "https://priyom.org/number-stations/morse/m14/fake-messages"
    fake_html = fetch_cached(fake_url)
    fp = TableParser()
    fp.feed(fake_html)
    fake_rows = []
    seen_fake = set()
    for t in fp.tables:
        if not t:
            continue
        hdr = [c.lower() for c in t[0]]
        if "message" in hdr:
            m_idx = hdr.index("message")
            for row in t[1:]:
                if len(row) > m_idx:
                    digs = re.sub(r"\D", "", row[m_idx])
                    if len(digs) >= 50 and digs not in seen_fake:
                        seen_fake.add(digs)
                        fake_rows.append(f"{fake_url}\t{digs}\n")
    # Also check <pre> blocks in case fake-messages uses <pre> outside tables
    for pre in re.findall(r"<pre[^>]*>(.*?)</pre>", fake_html, re.S | re.I):
        digs = re.sub(r"\D", "", pre)
        if len(digs) >= 50 and digs not in seen_fake:
            seen_fake.add(digs)
            fake_rows.append(f"{fake_url}\t{digs}\n")

    with open(OUT_FAKE, "w", encoding="utf-8") as f:
        f.writelines(fake_rows)

    print(f"S06/F01: {len(extra_rows)} unique messages -> {OUT_EXTRA}")
    print(f"Fake samples: {len(fake_rows)} -> {OUT_FAKE}")


if __name__ == "__main__":
    main()
