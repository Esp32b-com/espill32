#!/usr/bin/env python3
"""APOD -> 200x200 4-color (2 bits/pixel) image server for the Waveshare ESP32-S3 e-Paper 1.54G.

  NASA_API_KEY=<key> python apod_server.py                        # serve on 127.0.0.1:8765 (public images, rate limited)
  Optional env:  APOD_IMAGE_KEY=<secret>  require ?key= on /apod.bin (default: public)
                 NOTIFY_KEY=<secret>      enables the private /notify relay (falls back to APOD_KEY; off if neither is set)
                 APOD_RATE_PER_HOUR=60    max image downloads per IP per hour
  python apod_server.py test                                      # check the NASA sources

GET /apod.bin  -> 10000 bytes, ready to drop into the driver's frame buffer.
Pixel codes match the Waveshare driver: 0 black, 1 white, 2 yellow, 3 red; first pixel of each
byte in the top 2 bits. Serves a random image from a pool of prepared ones, so a press never
waits on NASA.

Sources, in order:
  Rights: only NASA-owned, non-copyrighted APOD pictures are served (copyrighted ones are skipped).
  1. science.nasa.gov APOD archive (recent days; scraped)
  2. api.nasa.gov APOD API (count=10 batch). Placeholder entries (the NASA logo that the API
     returns when it is broken) are discarded.
"""
import glob
import hmac
import io
import os
import random
import re
import sys
import threading
import time

import requests
from PIL import Image, ImageEnhance, ImageOps

NASA_KEY = os.environ.get("NASA_API_KEY", "DEMO_KEY")
POOL_DIR = os.environ.get("APOD_POOL", "pool")
POOL_MAX = 40     # images kept (oldest dropped)
WARM_COUNT = 5    # prepared at startup
SCI = "https://science.nasa.gov"
UA = {"User-Agent": "apod-eink/1.0"}
PALETTE = [(0, 0, 0), (255, 255, 255), (230, 200, 0), (190, 30, 30)]  # code 0..3
_lock = threading.Lock()
_last = None
_days_cache = (0.0, [])
_seen_days = set()

LINK_RE = re.compile(r'href=["\']((?:https://science\.nasa\.gov)?/image-article/[^"\'#?\s]+)', re.I)
OG_RES = [
    re.compile(r'<meta[^>]+property=["\']og:image["\'][^>]*content=["\']([^"\']+)', re.I),
    re.compile(r'<meta[^>]+content=["\']([^"\']+)["\'][^>]*property=["\']og:image["\']', re.I),
]
ASSET_RE = re.compile(
    r'https://assets\.science\.nasa\.gov/content/dam/science/cds/apod/apod/[^"\'\s<>)?]+?\.(?:jpe?g|png)', re.I)


# ---------- source 1: science.nasa.gov ----------
def scrape_day_urls():
    global _days_cache
    ts, urls = _days_cache
    if urls and time.time() - ts < 6 * 3600:
        return urls
    html = requests.get(SCI + "/apod/archive/", headers=UA, timeout=30).text
    out = []
    for h in LINK_RE.findall(html):
        u = h if h.startswith("http") else SCI + h
        if "apod" in u.lower() and u not in out:
            out.append(u)
    if not out:
        raise RuntimeError("no APOD /image-article/ links on the archive page")
    _days_cache = (time.time(), out)
    return out


def day_image_url(html):
    """Full-size APOD image URL from a day page (og:image first, then any APOD asset)."""
    for rx in OG_RES:
        m = rx.search(html)
        if m:
            a = ASSET_RE.search(m.group(1))
            if a:
                return a.group(0)
    a = ASSET_RE.search(html)
    return a.group(0) if a else None


TAG_RE = re.compile(r"<[^>]+>")


def is_nasa_owned(html):
    """Fail-closed rights check for a scraped day page: only images whose credit line names NASA and
    carries no copyright mark are used. Anything unclear (no credit line found, (c)/Copyright anywhere
    in it, no NASA) is skipped, because APOD also shows photographers' copyrighted pictures."""
    text = re.sub(r"\s+", " ", TAG_RE.sub(" ", html))
    i = text.lower().find("image credit")
    if i < 0:
        return False
    credit = text[i:i + 220]
    if re.search(r"copyright|\u00a9|&copy;|\(c\)", credit, re.I):
        return False
    return bool(re.search(r"\bNASA\b", credit))


def scrape_one():
    urls = scrape_day_urls()
    if len(_seen_days) >= len(urls):
        _seen_days.clear()
    fresh = [u for u in urls if u not in _seen_days]
    random.shuffle(fresh)
    for day in fresh[:15]:  # some days are videos, or copyrighted (skipped)
        _seen_days.add(day)
        html = requests.get(day, headers=UA, timeout=30).text
        if not is_nasa_owned(html):
            continue
        img_url = day_image_url(html)
        if not img_url:
            continue
        r = requests.get(img_url, headers=UA, timeout=90)
        r.raise_for_status()
        return Image.open(io.BytesIO(r.content))
    raise RuntimeError("no day page with an image found")


# ---------- source 2: api.nasa.gov ----------
def is_placeholder(e):
    text = (e.get("url") or "") + (e.get("hdurl") or "")
    return ("nasa-logo" in text or e.get("title") == "NASA Science"
            or str(e.get("explanation", "")).startswith("Discover the cosmos!"))


def api_batch(n=10, keep=3):
    r = requests.get("https://api.nasa.gov/planetary/apod",
                     params={"api_key": NASA_KEY, "count": n}, headers=UA, timeout=60)
    r.raise_for_status()
    imgs = []
    for e in r.json():
        if e.get("media_type") != "image" or is_placeholder(e):
            continue
        if e.get("copyright"):   # the API only sets this field for copyrighted pictures: never serve those
            continue
        try:
            im = requests.get(e["url"], headers=UA, timeout=90)
            im.raise_for_status()
            imgs.append(Image.open(io.BytesIO(im.content)))
        except Exception as ex:
            print("skip", e.get("date"), ex, file=sys.stderr)
        if len(imgs) >= keep:
            break
    if not imgs:
        raise RuntimeError("API returned no usable images (placeholders only?)")
    return imgs


def new_images():
    errs = []
    try:
        return [scrape_one()]
    except Exception as e:
        errs.append("scrape: %s" % e)
    try:
        return api_batch()
    except Exception as e:
        errs.append("api: %s" % e)
    raise RuntimeError("; ".join(errs))


# ---------- conversion ----------
def to_panel(img):
    try:
        img.draft("RGB", (600, 600))  # fast JPEG downscale for huge originals
    except Exception:
        pass
    img = ImageOps.fit(img.convert("RGB"), (200, 200), Image.LANCZOS)
    img = ImageOps.autocontrast(img, cutoff=1)
    img = ImageEnhance.Color(img).enhance(1.3)
    flat = [v for c in PALETTE for v in c]
    pal = Image.new("P", (1, 1))
    pal.putpalette(flat + [0] * (768 - len(flat)))
    px = [p if p < 4 else 0 for p in img.quantize(palette=pal, dither=Image.FLOYDSTEINBERG).getdata()]
    out = bytearray()
    for i in range(0, len(px), 4):
        a, b, c, d = px[i:i + 4]
        out.append(a << 6 | b << 4 | c << 2 | d)
    return bytes(out)


# ---------- pool ----------
def pool_files():
    return sorted(glob.glob(os.path.join(POOL_DIR, "*.bin")))


def add_one():
    """Fetch new image(s), convert, store in the pool (oldest dropped beyond POOL_MAX)."""
    os.makedirs(POOL_DIR, exist_ok=True)
    for img in new_images():
        path = os.path.join(POOL_DIR, "%d.bin" % time.time_ns())
        with open(path + ".tmp", "wb") as f:
            f.write(to_panel(img))
        os.replace(path + ".tmp", path)
    for old in pool_files()[:-POOL_MAX]:
        os.remove(old)


def _refill_one():
    if not _lock.acquire(blocking=False):
        return
    try:
        add_one()
    except Exception as e:
        print("refill failed:", e, file=sys.stderr)
    finally:
        _lock.release()


def warm():
    while len(pool_files()) < WARM_COUNT:
        try:
            with _lock:
                add_one()
        except Exception as e:
            print("warm failed:", e, file=sys.stderr)
            time.sleep(60)


def take_image():
    """Random image from the pool (never the same twice in a row); waits on NASA only if empty."""
    global _last
    files = pool_files()
    if not files:
        with _lock:
            if not pool_files():
                add_one()
        files = pool_files()
    choices = [f for f in files if f != _last] or files
    _last = random.choice(choices)
    threading.Thread(target=_refill_one, daemon=True).start()  # pool grows with use
    with open(_last, "rb") as f:
        return f.read()


# ---------- server / self-test ----------
_hits = {}


def rate_ok(ip, limit):
    now = time.time()
    h = [t for t in _hits.get(ip, []) if now - t < 3600]
    ok = len(h) < limit
    if ok:
        h.append(now)
    _hits[ip] = h
    if len(_hits) > 5000:  # forget idle addresses
        for k in [k for k, v in _hits.items() if not v or now - v[-1] > 3600]:
            _hits.pop(k, None)
    return ok


def serve():
    from flask import Flask, Response, abort, request
    app = Flask(__name__)
    image_key = os.environ.get("APOD_IMAGE_KEY", "")                       # empty = public
    notify_key = os.environ.get("NOTIFY_KEY") or os.environ.get("APOD_KEY", "")  # empty = relay disabled
    rate = int(os.environ.get("APOD_RATE_PER_HOUR", "60"))

    def client_ip():
        return (request.headers.get("CF-Connecting-IP")
                or request.headers.get("X-Forwarded-For", "").split(",")[0].strip()
                or request.remote_addr or "?")

    @app.get("/pills/health")
    @app.get("/health")
    def health():
        return Response("ok", mimetype="text/plain")

    @app.get("/pills/apod.bin")  # when the proxy keeps the /pills/ prefix
    @app.get("/apod.bin")
    def apod():
        if image_key and not hmac.compare_digest(request.args.get("key", ""), image_key):
            abort(401)
        if not rate_ok(client_ip(), rate):
            abort(429)
        return Response(take_image(), mimetype="application/octet-stream",
                        headers={"Cache-Control": "no-store"})

    @app.get("/pills/notify")  # private relay for the owner's Apps Script reminders -> ntfy
    @app.get("/notify")
    def notify():
        if not notify_key or not hmac.compare_digest(request.args.get("key", ""), notify_key):
            abort(404 if not notify_key else 401)
        topic = request.args.get("topic", "")
        if not re.fullmatch(r"[A-Za-z0-9_-]{1,64}", topic):
            abort(400)
        headers = {"Title": request.args.get("title", "Pill")[:80].encode("ascii", "ignore").decode() or "Pill",
                   "Priority": "high", "Tags": "pill"}
        token = os.environ.get("NTFY_TOKEN")
        if token:
            headers["Authorization"] = "Bearer " + token
        r = requests.post("https://ntfy.sh/" + topic, data=request.args.get("msg", "").encode(),
                          headers=headers, timeout=20)
        return Response(r.text[:200], status=200 if r.ok else 502, mimetype="text/plain")

    threading.Thread(target=warm, daemon=True).start()
    app.run(host="127.0.0.1", port=8765)


def selftest():
    print("== science.nasa.gov archive ==")
    try:
        urls = scrape_day_urls()
        print("day links found:", len(urls))
        for u in urls[:3]:
            html = requests.get(u, headers=UA, timeout=30).text
            print(" ", u, "->", day_image_url(html))
    except Exception as e:
        print("scrape FAILED:", e)
    print("== api.nasa.gov ==")
    try:
        r = requests.get("https://api.nasa.gov/planetary/apod",
                         params={"api_key": NASA_KEY, "count": 10}, headers=UA, timeout=60)
        print("HTTP", r.status_code)
        data = r.json()
        good = [e for e in data if e.get("media_type") == "image" and not is_placeholder(e)]
        print("entries: %d, real images: %d, placeholders: %d" % (len(data), len(good), len(data) - len(good)))
    except Exception as e:
        print("api FAILED:", e)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "test":
        selftest()
    else:
        serve()
