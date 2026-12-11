#!/usr/bin/env python3
"""Fetch all M14 and F06 schedule pages from Priyom.org and extract new unique messages >= 50 digits."""

import os
import re
import time
import urllib.request
from html.parser import HTMLParser

CACHE_DIR = "/tmp/priyom_cache"
CORPUS_PATH = os.path.expanduser("~/Downloads/russen/corpus_flat.txt")
OUT_PATH = os.path.expanduser("~/Downloads/russen/extra_m14_f06.txt")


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

    def handle_starttag(self, tag, attrs):
        if tag == "table":
            self.in_table = True
            self.cur_table = []
        elif tag == "tr" and self.in_table:
            self.in_row = True
            self.cur_row = []
        elif tag in ("td", "th") and self.in_row:
            self.in_cell = True
            self.cur_cell = []

    def handle_endtag(self, tag):
        if tag == "table" and self.in_table:
            self.tables.append(self.cur_table)
            self.in_table = False
        elif tag == "tr" and self.in_row:
            self.cur_table.append(self.cur_row)
            self.in_row = False
        elif tag in ("td", "th") and self.in_cell:
            txt = re.sub(r"\s+", " ", "".join(self.cur_cell)).strip()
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


def main():
    os.makedirs(CACHE_DIR, exist_ok=True)
    with open(CORPUS_PATH, encoding="utf-8") as f:
        existing_digits = [l.split("\t", 1)[1].strip() for l in f if "\t" in l]
    existing_set = set(existing_digits)

    # Gather all M14 and F06 links from index pages
    urls = set()
    for idx_url, pat in [
        ("https://priyom.org/number-stations/morse/m14", r"/number-stations/morse/m14/[a-zA-Z0-9_-]+"),
        ("https://priyom.org/number-stations/digital/f06", r"/number-stations/digital/f06[a]?/[a-zA-Z0-9_-]+"),
    ]:
        html = fetch_cached(idx_url)
        for m in re.findall(pat, html):
            urls.add("https://priyom.org" + m)

    seen_new = set()
    out_rows = []

    for url in sorted(urls):
        if url.endswith("/protocol") or url.endswith("/fake-messages"):
            fetch_cached(url)  # cache for Task 3
            continue
        html = fetch_cached(url)
        if not html:
            continue
        p = TableParser()
        p.feed(html)
        for t in p.tables:
            if not t:
                continue
            hdr = [c.lower() for c in t[0]]
            if "date" in hdr and "message" in hdr:
                m_idx = hdr.index("message")
                for row in t[1:]:
                    if len(row) > m_idx:
                        digs = re.sub(r"\D", "", row[m_idx])
                        if len(digs) < 50:
                            continue
                        if digs in existing_set or digs in seen_new:
                            continue
                        # Check exact substring against existing corpus
                        if any(digs in ex or ex in digs for ex in existing_digits if len(ex) >= 50):
                            continue
                        seen_new.add(digs)
                        out_rows.append(f"{url}\t{digs}\n")

    with open(OUT_PATH, "w", encoding="utf-8") as f:
        f.writelines(out_rows)

    print(f"Scanned {len(urls)} Priyom URLs. Wrote {len(out_rows)} new unique messages to {OUT_PATH}.")


if __name__ == "__main__":
    main()
