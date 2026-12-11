#!/usr/bin/env python3
"""Build data/m14_f06_metadata.tsv from data/corpus_flat.txt and cached Priyom.org HTML pages."""

import os
import re
from datetime import datetime
from html.parser import HTMLParser

CACHE_DIR = "/tmp/priyom_cache"
CORPUS_PATH = os.path.expanduser("~/Downloads/russen/corpus_flat.txt")
OUT_PATH = os.path.expanduser("~/Downloads/russen/m14_f06_metadata.tsv")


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


MONTHS = ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"]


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
    """Return list of dicts: {'utc': str, 'freqs_by_month': {1..12: str}}."""
    if not table or len(table) < 2:
        return []
    header = [h.lower() for h in table[0]]
    if "utc" not in header:
        return []
    utc_idx = header.index("utc")
    month_indices = {}
    for m_i, m_name in enumerate(MONTHS, 1):
        if m_name in header:
            month_indices[m_i] = header.index(m_name)

    slots = []
    for row in table[1:]:
        # Some rows omit Week/Day because of rowspan, so UTC might be at index 0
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


def parse_page(url):
    fn = os.path.join(
        CACHE_DIR, url.replace("https://priyom.org/", "").replace("/", "_") + ".html"
    )
    with open(fn, encoding="utf-8") as f:
        html = f.read()
    p = TableParser()
    p.feed(html)

    slots = []
    messages = []  # list of (date_iso, month_num, digits_str)
    for t in p.tables:
        if not t:
            continue
        hdr = [c.lower() for c in t[0]]
        if "utc" in hdr:
            slots.extend(parse_schedule_table(t))
        elif "date" in hdr and "message" in hdr:
            d_idx = hdr.index("date")
            m_idx = hdr.index("message")
            for row in t[1:]:
                if len(row) > max(d_idx, m_idx):
                    d_iso, m_num = parse_date(row[d_idx])
                    digs = re.sub(r"\D", "", row[m_idx])
                    if digs:
                        messages.append((d_iso, m_num, digs))
    return slots, messages


def main():
    with open(CORPUS_PATH, encoding="utf-8") as f:
        lines = f.readlines()

    target_nets = ("/m14/", "/f06/", "/f06a/", "/f01/")
    rows_out = []
    page_cache = {}
    unmatched = 0

    for orig_id, line in enumerate(lines):
        line = line.rstrip("\r\n")
        if "\t" not in line:
            continue
        url, digits = line.split("\t", 1)
        if not any(t in url for t in target_nets):
            continue

        if url not in page_cache:
            page_cache[url] = parse_page(url)
        slots, messages = page_cache[url]

        # Determine net and schedule from URL
        parts = url.rstrip("/").split("/")
        net = parts[-2].upper()
        schedule = parts[-1]

        # Match digits against messages on the page
        matched_msg = None
        for d_iso, m_num, page_digs in messages:
            if digits == page_digs or digits in page_digs:
                matched_msg = (d_iso, m_num)
                break
        if not matched_msg and len(digits) >= 40:
            tail = digits[-40:]
            mid = digits[30:70] if len(digits) >= 70 else digits[20:]
            for d_iso, m_num, page_digs in messages:
                if tail in page_digs or mid in page_digs:
                    matched_msg = (d_iso, m_num)
                    break

        if matched_msg:
            date_utc, m_num = matched_msg
            if slots:
                time_utc = "/".join(dict.fromkeys(s["utc"] for s in slots))
                freqs = []
                for s in slots:
                    if m_num and m_num in s["freqs_by_month"]:
                        freqs.append(s["freqs_by_month"][m_num])
                freq_khz = "/".join(dict.fromkeys(freqs)) if freqs else ""
            else:
                time_utc = ""
                freq_khz = ""
        else:
            date_utc = ""
            time_utc = ""
            freq_khz = ""
            unmatched += 1

        rows_out.append(
            f"{orig_id}\t{net}\t{schedule}\t{date_utc}\t{time_utc}\t{freq_khz}\t{url}\t{digits}\n"
        )

    with open(OUT_PATH, "w", encoding="utf-8") as f:
        f.write("orig_id\tnet\tschedule\tdate_utc\ttime_utc\tfreq_khz\turl\tdigits\n")
        f.writelines(rows_out)

    print(f"Wrote {len(rows_out)} rows to {OUT_PATH} (unmatched: {unmatched})")
    for r in rows_out:
        oid = int(r.split("\t")[0])
        if oid in (780, 811, 821, 838, 875, 878):
            cols = r.strip().split("\t")
            print(f"KEY #{oid}: net={cols[1]} sched={cols[2]} date={cols[3]} time={cols[4]} freq={cols[5]}")


if __name__ == "__main__":
    main()
