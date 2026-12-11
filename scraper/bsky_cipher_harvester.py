#!/usr/bin/env python3
"""
Netwerkbrede Bluesky-harvester voor versleutelde Russische marine-CW berichten (5-cijferige groepen).
- Doorzoekt heel Bluesky via searchPosts op 11111/22222-indicatoren en marine-roepnamen.
- Scant ontdekte relevante auteurs automatisch volledig (author snowball).
- Splitst 10/15-cijferige OCR-samenvoegingen, stript preamble-ruis en filtert SYNOP/TESAC/00883 weg.
- Ontdubbelt op bericht-inhoud (eerste 6 cijfergroepen) en is veilig pauzeerbaar met Ctrl+C.
"""

import json
import os
import re
import shutil
import signal
import subprocess
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

OUTPUT_FILE = "cipher_corpus.jsonl"
STATE_FILE = "harvester.state"
OCR_BIN = "/tmp/vision_ocr_helper_v2"

SEED_ACTORS = [
    "te3ej.bsky.social",
    "did:plc:ffw5bzicxpnkuo5ppvtkza57",
]

SEARCH_QUERIES = [
    '"11111" "BT"',
    '"22222" "BT"',
    '"11111" "AR"',
    '"22222" "AR"',
    '"11111" "FOR"',
    '"22222" "FOR"',
    '"Russian Navy" cipher',
    '"Russian Navy" Morse cipher',
    '"Russian Navy" "11111"',
    '"Russian Navy" "22222"',
    'UCTA5',
    'RMEV',
    'RBDF',
    'RMIK',
    'RBCY',
    'RCV "11111"',
    'RIW "11111"',
    'RMX "11111"',
    'RMP "11111"',
    '"SML FOR"',
    '"SME FOR"',
    '"SKL FOR"',
    'kilohertz CW "11111"',
    'kilohertz CW "22222"',
    'kHz CW "11111"',
    'kHz CW "22222"',
    '"5-figure" Russian Navy',
    '"five-figure" Russian Navy',
]

STOP_REQUESTED = False


def handle_sigint(signum, frame):
    global STOP_REQUESTED
    if not STOP_REQUESTED:
        print("\n[!] Pauze aangevraagd — rondt huidige batch af en slaat staat op...")
        STOP_REQUESTED = True
    else:
        os._exit(1)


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
    except Exception:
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


def api_get(endpoint: str, params: dict, token: str | None) -> dict:
    # searchPosts werkt vaak betrouwbaarder op public.api.bsky.app of bsky.social met token
    base = "https://bsky.social" if token else "https://public.api.bsky.app"
    url = f"{base}/xrpc/{endpoint}?{urllib.parse.urlencode(params)}"
    headers = {"Accept": "application/json"}
    if token:
        headers["Authorization"] = f"Bearer {token}"

    for attempt in range(4):
        try:
            req = urllib.request.Request(url, headers=headers)
            with urllib.request.urlopen(req, timeout=20) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except urllib.error.HTTPError as e:
            if e.code == 429:
                wait = 10 * (attempt + 1)
                print(f"\n[!] Rate limit (429), wacht {wait}s...")
                time.sleep(wait)
                continue
            if e.code in (400, 403) and token:
                # Fallback naar publieke API
                token = None
                base = "https://public.api.bsky.app"
                url = f"{base}/xrpc/{endpoint}?{urllib.parse.urlencode(params)}"
                headers.pop("Authorization", None)
                continue
            raise
        except (urllib.error.URLError, TimeoutError) as e:
            if attempt == 3:
                raise
            time.sleep(3)
    return {}


def extract_clean_groups(text: str) -> tuple[list[str], str | None]:
    """
    Extraheert 5-cijferige groepen, splitst 10/15-cijferige OCR-samenvoegingen
    (zoals 1111107193 -> 11111, 07193), en zoekt naar de cipher-indicator (11111/22222).
    """
    tokens = re.findall(r"\b\d{5,15}\b", text)
    all_groups: list[str] = []
    for tok in tokens:
        if len(tok) % 5 == 0:
            for i in range(0, len(tok), 5):
                all_groups.append(tok[i:i + 5])

    indicator = None
    payload = all_groups
    for idx, g in enumerate(all_groups):
        if g in ("11111", "22222"):
            indicator = g
            payload = all_groups[idx:]
            break

    return payload, indicator


def is_unencrypted_weather_or_ocean(text: str, groups: list[str]) -> bool:
    """Filtert bekende onversleutelde weer-, ijs- en TESAC-oceanografische berichten weg."""
    upper = text.upper()
    weather_markers = (
        "BBXX", "SYNOP", "TESAC", "SALINITY", "CURRENT REPORT",
        "KKXX", "KKHH", "KKKI", "KKIX", "WEATHER", "ICE REPORT",
        "PRIP MURMANSK", "AREA CLOSURE", "AIR TRANSPORT",
    )
    if any(m in upper for m in weather_markers):
        return True
    if any(g.startswith(("8887", "8888", "00883", "01160", "99687")) for g in groups[:5]):
        return True
    return False


def load_existing() -> tuple[set[str], set[str]]:
    seen_uris = set()
    seen_fingerprints = set()
    if not os.path.exists(OUTPUT_FILE):
        return seen_uris, seen_fingerprints
    with open(OUTPUT_FILE, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                obj = json.loads(line)
                if "uri" in obj:
                    seen_uris.add(obj["uri"])
                if "fingerprint" in obj:
                    seen_fingerprints.add(obj["fingerprint"])
            except json.JSONDecodeError:
                continue
    return seen_uris, seen_fingerprints


def load_state() -> dict:
    if os.path.exists(STATE_FILE):
        try:
            with open(STATE_FILE, "r", encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            pass
    return {
        "query_idx": 0,
        "query_cursor": None,
        "discovered_actors": list(SEED_ACTORS),
        "completed_actors": [],
        "actor_cursor": None,
    }


def save_state(state: dict) -> None:
    tmp = STATE_FILE + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(state, f, indent=2)
    os.replace(tmp, STATE_FILE)


def process_post(post: dict, has_ocr: bool, seen_uris: set[str], seen_fps: set[str], out_f) -> tuple[bool, str | None]:
    """
    Verwerkt één Bluesky post. Retourneert (is_opgeslagen, author_did_indien_interessant).
    """
    uri = post.get("uri", "")
    if not uri or uri in seen_uris:
        return False, None

    record = post.get("record", {})
    created_at = record.get("createdAt", "")
    text = record.get("text", "")
    author = post.get("author", {})
    author_did = author.get("did", "")
    author_handle = author.get("handle", "")

    # Snelle pre-check op onversleutelde tekst vóór we dure OCR doen
    if is_unencrypted_weather_or_ocean(text, []):
        seen_uris.add(uri)
        return False, None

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
    groups, indicator = extract_clean_groups(combined)

    if is_unencrypted_weather_or_ocean(combined, groups):
        seen_uris.add(uri)
        return False, None

    # Eis minimaal 10 groepen van 5 cijfers én óf een 11111/22222-indicator óf expliciete cipher-context
    upper = combined.upper()
    has_cipher_context = (
        indicator is not None
        or "CIPHER" in upper
        or "FOR RIW" in upper
        or "FOR RCV" in upper
        or "FOR RMX" in upper
        or "FOR RMP" in upper
        or "SML FOR" in upper
        or "SME FOR" in upper
        or "SKL FOR" in upper
    )

    seen_uris.add(uri)
    if len(groups) < 10 or not has_cipher_context:
        return False, None

    # Fingerprint van de eerste 6 echte payload-groepen (na evt. 11111/22222) om reposts te dedupliceren
    core_groups = groups[1:] if groups[0] in ("11111", "22222") else groups
    fp = "-".join(core_groups[:6])
    if fp in seen_fps:
        return False, author_did

    seen_fps.add(fp)
    entry = {
        "uri": uri,
        "author_handle": author_handle,
        "author_did": author_did,
        "created_at": created_at,
        "indicator": indicator,
        "group_count": len(groups),
        "fingerprint": fp,
        "groups": groups,
        "raw_text": combined,
    }
    out_f.write(json.dumps(entry, ensure_ascii=False) + "\n")
    out_f.flush()
    return True, author_did


def main() -> None:
    load_dotenv(".env")
    handle = os.getenv("BSKY_HANDLE", "").strip()
    password = os.getenv("BSKY_APP_PASSWORD", "").strip()

    token = None
    if handle and password:
        print(f"[*] Inloggen op Bluesky als {handle}...")
        token = bsky_login(handle, password)
        print("[*] Ingelogd!")

    has_ocr = ensure_ocr_helper()
    seen_uris, seen_fps = load_existing()
    state = load_state()

    print(f"[*] Gestart — al {len(seen_fps)} unieke cipher-berichten in {OUTPUT_FILE}.")

    with open(OUTPUT_FILE, "a", encoding="utf-8") as out_f:
        # FASE 1: Netwerkbreed zoeken op queries
        while state["query_idx"] < len(SEARCH_QUERIES) and not STOP_REQUESTED:
            q = SEARCH_QUERIES[state["query_idx"]]
            cursor = state["query_cursor"]
            print(f"\n[Zoekopdracht {state['query_idx'] + 1}/{len(SEARCH_QUERIES)}] Query: {q}")

            while not STOP_REQUESTED:
                params = {"q": q, "limit": 100, "sort": "latest"}
                if cursor:
                    params["cursor"] = cursor
                try:
                    data = api_get("app.bsky.feed.searchPosts", params, token)
                except Exception as e:
                    print(f"\n[!] Zoekfout ({e}), slaat staat op...")
                    save_state(state)
                    return

                posts = data.get("posts", [])
                if not posts:
                    break

                for p in posts:
                    if STOP_REQUESTED:
                        break
                    saved, new_did = process_post(p, has_ocr, seen_uris, seen_fps, out_f)
                    if new_did and new_did not in state["discovered_actors"] and new_did not in state["completed_actors"]:
                        state["discovered_actors"].append(new_did)
                        print(f"\n[+] Nieuwe relevante bron ontdekt: {p.get('author', {}).get('handle', new_did)}")

                print(f"\r    Unieke cipher-berichten: {len(seen_fps)} | Bronnen in wachtrij: {len(state['discovered_actors'])}   ", end="", flush=True)

                if STOP_REQUESTED:
                    save_state(state)
                    print(f"\n[*] Gepauzeerd tijdens zoekopdrachten! Staat opgeslagen in {STATE_FILE}.")
                    return

                cursor = data.get("cursor")
                state["query_cursor"] = cursor
                save_state(state)
                if not cursor:
                    break
                time.sleep(0.4)

            if not STOP_REQUESTED:
                state["query_idx"] += 1
                state["query_cursor"] = None
                save_state(state)

        # FASE 2: Volledige tijdlijn van alle ontdekte bronnen (Author Snowball)
        while state["discovered_actors"] and not STOP_REQUESTED:
            actor = state["discovered_actors"][0]
            cursor = state["actor_cursor"]
            print(f"\n[Bron-scan] Volledige tijdlijn van {actor} (nog {len(state['discovered_actors'])} te gaan)...")

            while not STOP_REQUESTED:
                params = {"actor": actor, "limit": 100}
                if cursor:
                    params["cursor"] = cursor
                try:
                    data = api_get("app.bsky.feed.getAuthorFeed", params, token)
                except Exception as e:
                    print(f"\n[!] Fout bij auteur {actor} ({e}), slaat staat op...")
                    save_state(state)
                    return

                feed = data.get("feed", [])
                if not feed:
                    break

                for item in feed:
                    if STOP_REQUESTED:
                        break
                    p = item.get("post", {})
                    saved, new_did = process_post(p, has_ocr, seen_uris, seen_fps, out_f)
                    if new_did and new_did not in state["discovered_actors"] and new_did not in state["completed_actors"]:
                        state["discovered_actors"].append(new_did)

                print(f"\r    Unieke cipher-berichten totaal: {len(seen_fps)}   ", end="", flush=True)

                if STOP_REQUESTED:
                    save_state(state)
                    print(f"\n[*] Gepauzeerd tijdens bron-scan! Staat opgeslagen in {STATE_FILE}.")
                    return

                cursor = data.get("cursor")
                state["actor_cursor"] = cursor
                save_state(state)
                if not cursor:
                    break
                time.sleep(0.3)

            if not STOP_REQUESTED:
                state["completed_actors"].append(actor)
                state["discovered_actors"].pop(0)
                state["actor_cursor"] = None
                save_state(state)

    print(f"\n\n[*] Oogst compleet! {len(seen_fps)} unieke versleutelde marineberichten opgeslagen in {OUTPUT_FILE}.")


if __name__ == "__main__":
    main()
