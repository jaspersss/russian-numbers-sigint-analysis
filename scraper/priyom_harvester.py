#!/usr/bin/env python3
"""
Verzamelt 5-cijferige Russische militaire & maritieme cijferberichten van Priyom.org
en voegt de al verzamelde echte cipher-berichten uit corpus_raw.jsonl samen in cipher_corpus.jsonl.
"""

from collections import deque
from html.parser import HTMLParser
import json
import os
import re
import signal
import time
import urllib.error
import urllib.parse
import urllib.request

OUTPUT_FILE = "cipher_corpus.jsonl"
STATE_FILE = "priyom.state"
BSKY_RAW_FILE = "corpus_raw.jsonl"

BASE_DOMAIN = "priyom.org"

# Startpagina's voor Russische militaire / maritieme netwerken en 5-cijferige stations op Priyom
SEED_URLS = [
    "https://priyom.org/military-stations/russia",
    "https://priyom.org/military-stations/russia/the-buzzer",
    "https://priyom.org/military-stations/russia/the-pip",
    "https://priyom.org/military-stations/russia/squeaky-wheel",
    "https://priyom.org/military-stations/russia/air-horn",
    "https://priyom.org/military-stations/russia/vega",
    "https://priyom.org/military-stations/russia/baran",
    "https://priyom.org/military-stations/russia/katok-65",
    "https://priyom.org/number-stations/morse",
    "https://priyom.org/number-stations/morse/m01",
    "https://priyom.org/number-stations/morse/m12",
    "https://priyom.org/number-stations/morse/m14",
    "https://priyom.org/number-stations/morse/m23",
    "https://priyom.org/number-stations/digital",
    "https://priyom.org/number-stations/digital/f01",
    "https://priyom.org/number-stations/digital/f06",
]

# Alleen subpagina's binnen deze paden volgen (jaararchieven, logs, stations)
ALLOWED_PREFIXES = (
    "/military-stations/russia",
    "/number-stations/morse",
    "/number-stations/digital",
)

STOP_REQUESTED = False


def handle_sigint(signum, frame):
    global STOP_REQUESTED
    if not STOP_REQUESTED:
        print("\n[!] Pauze aangevraagd — slaat huidige staat op...")
        STOP_REQUESTED = True
    else:
        os._exit(1)


signal.signal(signal.SIGINT, handle_sigint)


class PriyomHTMLParser(HTMLParser):
    """Haalt zowel interne links als tekstblokken per tabelrij / alinea uit HTML."""

    def __init__(self, base_url: str):
        super().__init__()
        self.base_url = base_url
        self.links: list[str] = []
        self.blocks: list[str] = []
        self._buf: list[str] = []
        self._skip_depth = 0
        self._block_tags = {"tr", "p", "li", "div", "pre", "blockquote", "td"}

    def handle_starttag(self, tag, attrs):
        tag = tag.lower()
        if tag in ("script", "style", "nav", "header", "footer"):
            self._skip_depth += 1
            return
        if tag == "a":
            for k, v in attrs:
                if k.lower() == "href" and v:
                    full = urllib.parse.urljoin(self.base_url, v).split("#")[0].rstrip("/")
                    self.links.append(full)
        if tag in self._block_tags and self._buf:
            txt = " ".join("".join(self._buf).split())
            if txt:
                self.blocks.append(txt)
            self._buf = []

    def handle_endtag(self, tag):
        tag = tag.lower()
        if tag in ("script", "style", "nav", "header", "footer") and self._skip_depth > 0:
            self._skip_depth -= 1
            return
        if tag in self._block_tags and self._buf:
            txt = " ".join("".join(self._buf).split())
            if txt:
                self.blocks.append(txt)
            self._buf = []

    def handle_data(self, data):
        if self._skip_depth == 0:
            self._buf.append(data)


def fetch_html(url: str) -> str | None:
    headers = {
        "User-Agent": "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Safari/605.1.15",
        "Accept": "text/html,application/xhtml+xml",
    }
    for attempt in range(3):
        try:
            req = urllib.request.Request(url, headers=headers)
            with urllib.request.urlopen(req, timeout=20) as resp:
                ctype = resp.headers.get("Content-Type", "")
                if "text/html" not in ctype and "application/xhtml" not in ctype:
                    return None
                return resp.read().decode("utf-8", errors="replace")
        except urllib.error.HTTPError as e:
            if e.code in (404, 403, 410):
                return None
            if e.code == 429:
                time.sleep(10)
                continue
            return None
        except Exception:
            if attempt == 2:
                return None
            time.sleep(2)
    return None


def is_valid_crawl_url(url: str) -> bool:
    parsed = urllib.parse.urlparse(url)
    if parsed.scheme not in ("http", "https"):
        return False
    if parsed.netloc not in (BASE_DOMAIN, "www." + BASE_DOMAIN):
        return False
    if parsed.query:
        return False
    path = parsed.path.rstrip("/")
    if any(path.endswith(ext) for ext in (".mp3", ".ogg", ".wav", ".jpg", ".png", ".pdf", ".zip")):
        return False
    return any(path == p or path.startswith(p + "/") for p in ALLOWED_PREFIXES)


def extract_five_digit_groups(text: str) -> list[str]:
    tokens = re.findall(r"\b\d{5,15}\b", text)
    groups = []
    for tok in tokens:
        if len(tok) % 5 == 0:
            for i in range(0, len(tok), 5):
                groups.append(tok[i:i + 5])
    return groups


def import_bluesky_ciphers(seen_fps: set[str], out_f) -> int:
    """Importeert de al verzamelde echte cipher-berichten uit corpus_raw.jsonl."""
    if not os.path.exists(BSKY_RAW_FILE):
        return 0
    added = 0
    with open(BSKY_RAW_FILE, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError:
                continue

            txt = obj.get("raw_text", "")
            upper = txt.upper()
            groups = extract_five_digit_groups(txt)

            # Strip preamble vóór 11111 / 22222
            indicator = None
            for idx, g in enumerate(groups):
                if g in ("11111", "22222"):
                    indicator = g
                    groups = groups[idx:]
                    break

            has_cipher = indicator is not None or "CIPHER" in upper
            is_met = any(k in upper for k in ("KKXX", "KKHH", "KKKI", "KKIX", "TESAC", "WEATHER", "SALINITY")) or any(
                g.startswith(("00883", "01160", "8887", "8888")) for g in groups[:4]
            )

            if has_cipher and not is_met and len(groups) >= 10:
                core = groups[1:] if groups[0] in ("11111", "22222") else groups
                fp = "-".join(core[:6])
                if fp not in seen_fps:
                    seen_fps.add(fp)
                    entry = {
                        "source": "bluesky",
                        "url": obj.get("uri", ""),
                        "date": obj.get("created_at", ""),
                        "indicator": indicator,
                        "group_count": len(groups),
                        "fingerprint": fp,
                        "groups": groups,
                        "raw_text": txt,
                    }
                    out_f.write(json.dumps(entry, ensure_ascii=False) + "\n")
                    added += 1
    return added


def load_existing_fps() -> set[str]:
    fps = set()
    if not os.path.exists(OUTPUT_FILE):
        return fps
    with open(OUTPUT_FILE, "r", encoding="utf-8") as f:
        for line in f:
            try:
                obj = json.loads(line)
                if "fingerprint" in obj:
                    fps.add(obj["fingerprint"])
            except Exception:
                continue
    return fps


def load_state() -> dict:
    if os.path.exists(STATE_FILE):
        try:
            with open(STATE_FILE, "r", encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            pass
    return {
        "queue": list(SEED_URLS),
        "visited": [],
    }


def save_state(state: dict) -> None:
    tmp = STATE_FILE + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(state, f, indent=2)
    os.replace(tmp, STATE_FILE)


def main() -> None:
    seen_fps = load_existing_fps()
    state = load_state()
    visited = set(state["visited"])
    queue = deque([u for u in state["queue"] if u not in visited])

    with open(OUTPUT_FILE, "a", encoding="utf-8") as out_f:
        bsky_added = import_bluesky_ciphers(seen_fps, out_f)
        if bsky_added:
            print(f"[*] {bsky_added} schone Bluesky-cipherberichten geïmporteerd uit {BSKY_RAW_FILE}.")

        print(f"[*] Start Priyom-crawl ({len(queue)} start-URL's in wachtrij, al {len(seen_fps)} unieke cipher-berichten)...")

        pages_scanned = 0
        while queue and not STOP_REQUESTED:
            url = queue.popleft()
            if url in visited:
                continue
            visited.add(url)
            pages_scanned += 1

            html = fetch_html(url)
            if not html:
                continue

            parser = PriyomHTMLParser(url)
            parser.feed(html)

            # Voeg relevante subpagina's toe aan de wachtrij
            for link in parser.links:
                if link not in visited and is_valid_crawl_url(link):
                    queue.append(link)

            # Zoek blokken met 5-cijferige cipher-reeksen (minimaal 4 groepen per logregel;
            # Monolith-berichten op Buzzer/Pip hebben vaak 4-12 5-cijfergroepen per bericht)
            for block in parser.blocks:
                # Sla navigatie/tabellen met losse frequentielijsten over
                if "kHz" in block and len(block) > 400:
                    continue
                groups = extract_five_digit_groups(block)
                if len(groups) < 4:
                    continue
                # Filter duidelijke frequentielijsten (veel groepen tussen 03000 en 29999 oplopend)
                if all(3000 <= int(g) <= 29999 for g in groups) and len(groups) >= 5:
                    continue

                core = groups[1:] if groups[0] in ("11111", "22222") else groups
                fp = "-".join(core[:min(6, len(core))])
                if fp in seen_fps:
                    continue

                seen_fps.add(fp)
                entry = {
                    "source": "priyom",
                    "url": url,
                    "group_count": len(groups),
                    "fingerprint": fp,
                    "groups": groups,
                    "raw_text": block[:1000],
                }
                out_f.write(json.dumps(entry, ensure_ascii=False) + "\n")

            out_f.flush()
            print(
                f"\r[*] Pagina's: {pages_scanned} | Wachtrij: {len(queue)} | Unieke cipher-berichten: {len(seen_fps)}   ",
                end="",
                flush=True,
            )

            if pages_scanned % 5 == 0 or STOP_REQUESTED:
                state["visited"] = list(visited)
                state["queue"] = list(queue)
                save_state(state)

            time.sleep(0.5)

        state["visited"] = list(visited)
        state["queue"] = list(queue)
        save_state(state)

    print(f"\n\n[*] Klaar! Totaal {len(seen_fps)} unieke cipher-berichten opgeslagen in {OUTPUT_FILE}.")


if __name__ == "__main__":
    main()
