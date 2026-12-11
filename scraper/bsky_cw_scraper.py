#!/usr/bin/env python3
"""
Haalt alle posts en CW-transcripties op van te3ej.bsky.social.
- Leest bestaande corpus_raw.jsonl in om dubbele entries over te slaan.
- Slaat voortgang/cursor op in scraper.state zodat je veilig met Ctrl+C kunt pauzeren.
- Gebruikt ImageIO + macOS Vision (.fast) voor snelle lokale OCR.
"""

import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

TARGET_ACTOR = "te3ej.bsky.social"
OUTPUT_FILE = "corpus_raw.jsonl"
STATE_FILE = "scraper.state"
OCR_BIN = "/tmp/vision_ocr_helper_v2"

STOP_REQUESTED = False


def handle_sigint(signum, frame):
    global STOP_REQUESTED
    if not STOP_REQUESTED:
        print("\n[!] Pauze aangevraagd — rondt huidige post af en slaat staat op...")
        STOP_REQUESTED = True
    else:
        sys.exit(1)


signal.signal(signal.SIGINT, handle_sigint)


def load_dotenv(path: str = ".env") -> None:
    if not os.path.exists(path):
        return
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            k, v = line.split("=", 1)
            k = k.strip()
            v = v.strip().strip('"').strip("'")
            if k and k not in os.environ:
                os.environ[k] = v


def ensure_ocr_helper() -> bool:
    if os.path.exists(OCR_BIN):
        return True
    if not shutil.which("swiftc"):
        return False

    swift_src = """
    import Foundation
    import Vision
    import ImageIO

    guard CommandLine.arguments.count > 1 else { exit(0) }
    let url = URL(fileURLWithPath: CommandLine.arguments[1])
    guard let src = CGImageSourceCreateWithURL(url as CFURL, nil),
          let cgImg = CGImageSourceCreateImageAtIndex(src, 0, nil) else { exit(0) }

    if cgImg.width < 100 || cgImg.height < 50 { exit(0) }

    let req = VNRecognizeTextRequest()
    req.recognitionLevel = .fast
    req.usesLanguageCorrection = false

    let handler = VNImageRequestHandler(cgImage: cgImg, options: [:])
    try? handler.perform([req])
    for obs in req.results ?? [] {
        if let top = obs.topCandidates(1).first {
            print(top.string)
        }
    }
    """
    with tempfile.NamedTemporaryFile(suffix=".swift", mode="w", delete=False) as src:
        src.write(swift_src)
        src_path = src.name
    try:
        subprocess.run(["swiftc", "-O", src_path, "-o", OCR_BIN], check=True, timeout=30)
        return True
    except Exception as e:
        print(f"[!] Kon Vision OCR niet compileren ({e}), slaat afbeeldingen over.")
        return False
    finally:
        if os.path.exists(src_path):
            os.remove(src_path)


def macos_vision_ocr(image_url: str) -> str:
    with tempfile.NamedTemporaryFile(suffix=".jpg", delete=True) as tmp:
        urllib.request.urlretrieve(image_url, tmp.name)
        res = subprocess.run([OCR_BIN, tmp.name], text=True, capture_output=True, timeout=8)
        return res.stdout.strip()


def bsky_login(handle: str, password: str) -> str:
    url = "https://bsky.social/xrpc/com.atproto.server.createSession"
    payload = json.dumps({"identifier": handle, "password": password}).encode("utf-8")
    req = urllib.request.Request(url, data=payload, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=20) as resp:
        return json.loads(resp.read().decode("utf-8"))["accessJwt"]


def fetch_feed(actor: str, token: str | None, cursor: str | None = None) -> dict:
    base = "https://bsky.social" if token else "https://public.api.bsky.app"
    params = {"actor": actor, "limit": 100}
    if cursor:
        params["cursor"] = cursor
    url = f"{base}/xrpc/app.bsky.feed.getAuthorFeed?{urllib.parse.urlencode(params)}"
    headers = {"Accept": "application/json"}
    if token:
        headers["Authorization"] = f"Bearer {token}"

    for attempt in range(4):
        try:
            req = urllib.request.Request(url, headers=headers)
            with urllib.request.urlopen(req, timeout=20) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except (urllib.error.URLError, TimeoutError) as e:
            if attempt == 3:
                raise
            print(f"\n[!] Netwerkdip ({e}), probeert opnieuw over 3s...")
            time.sleep(3)
    return {}


def extract_five_digit_groups(text: str) -> list[str]:
    return re.findall(r"\b\d{5}\b", text)


def is_likely_synop(text: str, groups: list[str]) -> bool:
    upper = text.upper()
    if "BBXX" in upper or "SYNOP" in upper:
        return True
    if "11111" not in groups and any(g.startswith("99") for g in groups[:4]):
        return True
    return False


def load_existing_uris(path: str) -> set[str]:
    uris = set()
    if not os.path.exists(path):
        return uris
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                obj = json.loads(line)
                if "uri" in obj:
                    uris.add(obj["uri"])
            except json.JSONDecodeError:
                continue
    return uris


def load_state() -> dict:
    if os.path.exists(STATE_FILE):
        try:
            with open(STATE_FILE, "r", encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            pass
    return {"cursor": None, "fetched": 0, "skipped_synop": 0, "done": False}


def save_state(state: dict) -> None:
    tmp_file = STATE_FILE + ".tmp"
    with open(tmp_file, "w", encoding="utf-8") as f:
        json.dump(state, f, indent=2)
    os.replace(tmp_file, STATE_FILE)


def main() -> None:
    load_dotenv(".env")
    handle = os.getenv("BSKY_HANDLE", "").strip()
    password = os.getenv("BSKY_APP_PASSWORD", "").strip()
    target = os.getenv("BSKY_TARGET", TARGET_ACTOR).strip()

    seen_uris = load_existing_uris(OUTPUT_FILE)
    state = load_state()

    if state.get("done"):
        print(f"[*] Volledig archief is al opgehaald! ({len(seen_uris)} unieke CW-berichten in {OUTPUT_FILE})")
        print("[*] Verwijder scraper.state als je opnieuw wilt scannen op nieuwe posts.")
        return

    token = None
    if handle and password:
        print(f"[*] Inloggen op Bluesky als {handle}...")
        token = bsky_login(handle, password)
        print("[*] Ingelogd!")

    has_ocr = ensure_ocr_helper()

    cursor = state.get("cursor")
    fetched = state.get("fetched", 0)
    skipped_synop = state.get("skipped_synop", 0)

    if cursor:
        print(f"[*] Hervatten vanaf opgeslagen cursor (al {fetched} posts bekeken, {len(seen_uris)} CW-berichten in bestand)...")
    elif seen_uris:
        print(f"[*] {len(seen_uris)} bestaande CW-berichten ingelezen; loopt door archief zonder duplicaten...")

    with open(OUTPUT_FILE, "a", encoding="utf-8") as out:
        while not STOP_REQUESTED:
            try:
                data = fetch_feed(target, token, cursor)
            except Exception as e:
                print(f"\n[!] Verbinding verbroken ({e}). Staat opgeslagen in {STATE_FILE} — start later opnieuw om te hervatten.")
                save_state({"cursor": cursor, "fetched": fetched, "skipped_synop": skipped_synop, "done": False})
                return

            feed = data.get("feed", [])
            if not feed:
                save_state({"cursor": None, "fetched": fetched, "skipped_synop": skipped_synop, "done": True})
                break

            for item in feed:
                if STOP_REQUESTED:
                    break

                fetched += 1
                post = item.get("post", {})
                record = post.get("record", {})
                created_at = record.get("createdAt", "")
                uri = post.get("uri", "")
                text = record.get("text", "")

                if uri in seen_uris:
                    if fetched % 10 == 0:
                        print(f"\r[*] Posts: {fetched} | CW totaal: {len(seen_uris)} | SYNOP: {skipped_synop} (overgeslagen: al bekend)   ", end="", flush=True)
                    continue

                ocr_texts = []
                if has_ocr:
                    embed = post.get("embed", {})
                    images = embed.get("images", [])
                    if not images and "media" in embed:
                        images = embed["media"].get("images", [])
                    for img in images:
                        fullsize = img.get("fullsize")
                        if fullsize:
                            try:
                                ocr_texts.append(macos_vision_ocr(fullsize))
                            except Exception:
                                pass

                combined = "\n".join([text] + ocr_texts).strip()
                groups = extract_five_digit_groups(combined)

                if len(groups) >= 8:
                    if is_likely_synop(combined, groups):
                        skipped_synop += 1
                    else:
                        entry = {
                            "uri": uri,
                            "created_at": created_at,
                            "group_count": len(groups),
                            "has_11111": "11111" in groups,
                            "groups": groups,
                            "raw_text": combined,
                        }
                        out.write(json.dumps(entry, ensure_ascii=False) + "\n")
                        out.flush()
                        seen_uris.add(uri)

                if fetched % 10 == 0:
                    print(f"\r[*] Posts: {fetched} | CW totaal: {len(seen_uris)} | SYNOP gefilterd: {skipped_synop}   ", end="", flush=True)

            if STOP_REQUESTED:
                save_state({"cursor": cursor, "fetched": fetched, "skipped_synop": skipped_synop, "done": False})
                print(f"\n[*] Netjes gepauzeerd! Staat opgeslagen in {STATE_FILE}.")
                return

            cursor = data.get("cursor")
            save_state({"cursor": cursor, "fetched": fetched, "skipped_synop": skipped_synop, "done": cursor is None})
            if not cursor:
                break

    print(f"\n\n[*] Klaar! Alle {len(seen_uris)} unieke CW-berichten staan in {OUTPUT_FILE}.")


if __name__ == "__main__":
    main()
