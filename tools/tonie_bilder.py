#!/usr/bin/env python3
"""
tonie_bilder.py - Bilder fuer OpenToniesReborn holen und auf den Flipper bringen.

Was es macht:
  1. Liest, welche Tonies auf deinem Flipper liegen (/ext/nfc/Toniebox Figuren/...).
  2. Laedt die Tonie-Liste der Community (toniebox-reverse-engineering/tonies-json)
     und sucht zu jeder Datei das passende Bild.
  3. Laedt die Bilder, macht daraus 64x80-Schwarzweiss-Bilder fuer den Flipper.
  4. Schreibt sie nach /ext/apps_data/toniekids/icons_p/... auf den Flipper.

Drei Wege:
  python tonie_bilder.py                 Flipper per USB-Kabel (qFlipper vorher schliessen!)
  python tonie_bilder.py --port COM5     wie oben, Port von Hand
  python tonie_bilder.py --sd E:\\        SD-Karte im Kartenleser
  python tonie_bilder.py --out bilder    nur Ordner erzeugen (selbst mit qFlipper kopieren);
                                         dann braucht es --liste oder --sd fuer die Dateiliste

Weitere Schalter:
  --neu       vorhandene Bilder ueberschreiben (sonst werden sie uebersprungen)
  --trocken   nur anzeigen, welche Bilder gefunden werden, nichts schreiben

Benoetigt: pip install pillow rapidfuzz pyserial

Die Bilder gehoeren Boxine (tonies). Das Tool laedt sie nur fuer deinen eigenen
Gebrauch auf deinen Flipper; bitte nicht weiterverbreiten.
"""
import argparse
import hashlib
import io
import json
import os
import re
import sys
import time
import urllib.request
from concurrent.futures import ThreadPoolExecutor

try:
    from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont, ImageOps
    from rapidfuzz import fuzz
except ImportError:
    sys.exit("Bitte zuerst installieren:  pip install pillow rapidfuzz pyserial")

TONIE_DIR = "/ext/nfc/Toniebox Figuren"
ICON_DIR = "/ext/apps_data/toniekids/icons_p"
TONIES_JSON = "https://raw.githubusercontent.com/toniebox-reverse-engineering/tonies-json/release/tonies.json"
W, H = 64, 80
CACHE = os.path.join(os.path.expanduser("~"), ".opentonies_bilder")


def say(*a):
    print(*a, flush=True)


# ---------------------------------------------------------------- Flipper per USB
class FlipperCLI:
    PROMPT = b">: "

    def __init__(self, port):
        import serial

        self.s = serial.Serial(port, 230400, timeout=0.2)
        time.sleep(0.3)
        self.s.reset_input_buffer()
        self.s.write(b"\r\n")
        self._until(self.PROMPT, 5)

    def _until(self, token, timeout=10.0):
        buf = b""
        end = time.time() + timeout
        while time.time() < end:
            chunk = self.s.read(4096)
            if chunk:
                buf += chunk
                if token in buf:
                    return buf
        raise RuntimeError("Flipper antwortet nicht (qFlipper offen? Kabel?)")

    def cmd(self, line, timeout=10.0):
        self.s.write(line.encode("utf-8") + b"\r")
        out = self._until(b"\n" + self.PROMPT, timeout).decode("utf-8", "replace")
        lines = out.replace("\r", "").split("\n")
        return lines[1:-1]  # erste Zeile = Echo, letzte = Prompt

    def list(self, path):
        dirs, files = [], []
        for l in self.cmd('storage list "%s"' % path):
            m = re.match(r"\s*\[D\] (.*)$", l)
            if m:
                dirs.append(m.group(1))
                continue
            m = re.match(r"\s*\[F\] (.*) \d+b$", l)
            if m:
                files.append(m.group(1))
        return dirs, files

    def mkdir(self, path):
        self.cmd('storage mkdir "%s"' % path)

    def write(self, path, data):
        self.cmd('storage remove "%s"' % path)  # write_chunk haengt sonst an
        self.s.write(('storage write_chunk "%s" %d\r' % (path, len(data))).encode("utf-8"))
        got = self._until(b"Ready", 5)
        if b"Ready" not in got:
            raise RuntimeError("Schreiben abgelehnt: " + path)
        self.s.write(data)
        self._until(self.PROMPT, 10)

    def close(self):
        self.s.close()


def find_port():
    from serial.tools import list_ports

    for p in list_ports.comports():
        if p.vid == 0x0483 and p.pid == 0x5740:
            return p.device
    return None


class SdCard:
    def __init__(self, root):
        self.root = root

    def _p(self, path):
        assert path.startswith("/ext/")
        return os.path.join(self.root, *path[len("/ext/"):].split("/"))

    def list(self, path):
        p = self._p(path)
        if not os.path.isdir(p):
            return [], []
        e = os.listdir(p)
        return ([x for x in e if os.path.isdir(os.path.join(p, x))],
                [x for x in e if os.path.isfile(os.path.join(p, x))])

    def mkdir(self, path):
        os.makedirs(self._p(path), exist_ok=True)

    def write(self, path, data):
        with open(self._p(path), "wb") as f:
            f.write(data)


class OutFolder(SdCard):
    """Wie SD-Karte, aber nur ein Ordner auf dem PC (Inhalt = apps_data/toniekids/icons_p)."""

    def _p(self, path):
        assert path.startswith(ICON_DIR)
        return os.path.join(self.root, *[x for x in path[len(ICON_DIR):].split("/") if x])


# ---------------------------------------------------------------- Dateiliste
def list_tonies(dev):
    """Relative Pfade 'Serie/Folge.nfc' und 'Serie/Ordner/Folge.nfc'."""
    rel = []
    series, _ = dev.list(TONIE_DIR)
    for s in sorted(series):
        d1, f1 = dev.list(TONIE_DIR + "/" + s)
        rel += [s + "/" + f for f in f1 if f.lower().endswith(".nfc")]
        for d in d1:
            _, f2 = dev.list(TONIE_DIR + "/" + s + "/" + d)
            rel += [s + "/" + d + "/" + f for f in f2 if f.lower().endswith(".nfc")]
    return rel


def existing_icons(dev):
    have = set()

    def walk(path, prefix):
        d, f = dev.list(path)
        for x in f:
            have.add(prefix + x)
        for x in d:
            walk(path + "/" + x, prefix + x + "/")

    try:
        walk(ICON_DIR, "")
    except Exception:
        pass
    return have


# ---------------------------------------------------------------- Zuordnung
def norm(s):
    s = (s or "").lower()
    for a, b in (("ä", "ae"), ("ö", "oe"), ("ü", "ue"), ("ß", "ss")):
        s = s.replace(a, b)
    return re.sub(r"[^a-z0-9]+", " ", s).strip()


def load_tonies():
    os.makedirs(CACHE, exist_ok=True)
    cp = os.path.join(CACHE, "tonies.json")
    if not os.path.exists(cp) or time.time() - os.path.getmtime(cp) > 7 * 86400:
        say("Lade Tonie-Liste ...")
        data = urllib.request.urlopen(TONIES_JSON, timeout=60).read()
        with open(cp, "wb") as f:
            f.write(data)
    d = json.load(open(cp, encoding="utf-8"))
    out = []
    for x in d:
        if not x.get("pic"):
            continue
        out.append((norm(x.get("series")), norm(x.get("episodes")), norm(x.get("title")),
                    x["pic"], x.get("language") == "de-de"))
    return out


def match(rel, C):
    parts = rel[:-4].split("/")
    fn = norm(parts[-1])
    sers = [norm(parts[0])] + ([norm(parts[-2])] if len(parts) > 2 else [])
    best = (0, None)
    cands = []
    for ser in sers:
        ep = fn[len(ser):].strip() if ser and fn.startswith(ser) else fn
        if len(ser) < 3:
            continue
        sc = [c for c in C if len(c[0]) >= 3 and
              (fuzz.token_set_ratio(ser, c[0]) >= 85 or (len(ser) >= 5 and c[2].startswith(ser)))]
        cands += sc
        for s_, e, t, pic, de in sc:
            r = max(fuzz.token_sort_ratio(ep, e), fuzz.token_set_ratio(fn, t) - 5) + (1 if de else 0)
            if r > best[0]:
                best = (r, pic)
    if best[0] >= 83:
        return "episode", best[1]
    if cands:
        de = [c for c in cands if c[4]] or cands
        return "series", de[0][3]
    return None, None


# ---------------------------------------------------------------- Bild umwandeln
def fetch(url):
    cd = os.path.join(CACHE, "pics")
    os.makedirs(cd, exist_ok=True)
    cp = os.path.join(cd, hashlib.md5(url.encode()).hexdigest())
    if os.path.exists(cp):
        return open(cp, "rb").read()
    for _ in range(3):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
            data = urllib.request.urlopen(req, timeout=20).read()
            with open(cp, "wb") as f:
                f.write(data)
            return data
        except Exception:
            time.sleep(0.5)
    return None


def autocrop(rgb, thr=18):
    g = rgb.convert("L")
    diff = ImageChops.difference(g, Image.new("L", g.size, 255))
    bb = diff.point(lambda p: 255 if p > thr else 0).getbbox()
    if bb:
        x0, y0, x1, y1 = bb
        return rgb.crop((max(0, x0 - 2), max(0, y0 - 2), min(rgb.width, x1 + 2), min(rgb.height, y1 + 2)))
    return rgb


def atkinson(g):
    w, h = g.size
    a = [float(v) for v in g.convert("L").tobytes()]
    for y in range(h):
        for x in range(w):
            i = y * w + x
            old = a[i]
            new = 255.0 if old > 110 else 0.0
            a[i] = new
            e = (old - new) / 8.0
            for dx, dy in ((1, 0), (2, 0), (-1, 1), (0, 1), (1, 1), (0, 2)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < w and 0 <= ny < h:
                    a[ny * w + nx] += e
    o = Image.new("1", (w, h))
    o.putdata([1 if v > 127 else 0 for v in a])
    return o


def pack(bw):
    """Flipper-Format: Byte Breite, Byte Hoehe, dann Zeilen, LSB zuerst, 1 = schwarz."""
    w, h = bw.size
    px = bw.load()
    out = bytearray([w, h])
    for y in range(h):
        for bxo in range((w + 7) // 8):
            b = 0
            for bit in range(8):
                x = bxo * 8 + bit
                if x < w and px[x, y] == 0:
                    b |= 1 << bit
            out.append(b)
    return bytes(out)


def render(raw):
    im = Image.open(io.BytesIO(raw)).convert("RGBA")
    rgb = Image.alpha_composite(Image.new("RGBA", im.size, (255, 255, 255, 255)), im).convert("RGB")
    r = autocrop(rgb).convert("L")
    r.thumbnail((W, H), Image.LANCZOS)
    c = Image.new("L", (W, H), 255)
    c.paste(r, ((W - r.width) // 2, (H - r.height) // 2))
    mask = c.point(lambda p: 255 if p < 250 else 0)
    mask = (mask.filter(ImageFilter.MinFilter(3)).filter(ImageFilter.MaxFilter(3))
            .filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.MinFilter(3)))
    inner = atkinson(ImageOps.autocontrast(c, cutoff=3))
    ring = ImageChops.subtract(mask, mask.filter(ImageFilter.MinFilter(3)))
    pm, pr, pi = mask.load(), ring.load(), inner.load()
    out = Image.new("1", (W, H), 1)
    po = out.load()
    for y in range(H):
        for x in range(W):
            if pr[x, y] > 127 or (pm[x, y] > 127 and pi[x, y] == 0):
                po[x, y] = 0
    return pack(out)


def fallback(name):
    im = Image.new("L", (W, H), 255)
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([1, 1, W - 2, H - 2], radius=6, outline=0, width=2)
    ini = "".join(w[0] for w in name.replace("-", " ").split()[:3]).upper() or "?"
    try:
        f = ImageFont.truetype("arialbd.ttf", 26)
    except Exception:
        f = ImageFont.load_default()
    bb = d.textbbox((0, 0), ini, font=f)
    d.text(((W - (bb[2] - bb[0])) // 2 - bb[0], (H - (bb[3] - bb[1])) // 2 - bb[1]), ini, font=f, fill=0)
    return pack(im.convert("1"))


# ---------------------------------------------------------------- Hauptteil
def main():
    ap = argparse.ArgumentParser(description="Tonie-Bilder fuer OpenToniesReborn")
    ap.add_argument("--port", help="COM-Port des Flippers (sonst automatisch)")
    ap.add_argument("--sd", help="Laufwerk/Ordner der SD-Karte, z.B. E:\\")
    ap.add_argument("--out", help="nur in diesen Ordner schreiben")
    ap.add_argument("--liste", help="Textdatei mit Pfaden /ext/nfc/Toniebox Figuren/... (fuer --out)")
    ap.add_argument("--neu", action="store_true", help="vorhandene Bilder ueberschreiben")
    ap.add_argument("--trocken", action="store_true", help="nur anzeigen, nichts schreiben")
    a = ap.parse_args()

    src = None
    if a.sd:
        src = SdCard(a.sd)
    elif not (a.out and a.liste):
        port = a.port or find_port()
        if not port:
            sys.exit("Kein Flipper gefunden. Kabel dran? qFlipper geschlossen? Oder --sd / --port nutzen.")
        say("Flipper an", port)
        src = FlipperCLI(port)
    dst = OutFolder(a.out) if a.out else src

    if a.liste:
        rel = [l.strip()[len(TONIE_DIR) + 1:] for l in open(a.liste, encoding="utf-8")
               if l.strip().startswith(TONIE_DIR + "/") and l.strip().lower().endswith(".nfc")]
    else:
        say("Lese Tonies auf dem Flipper ...")
        rel = list_tonies(src)
    say(len(rel), "Tonie-Dateien gefunden")
    if not rel:
        sys.exit("Keine .nfc-Dateien unter " + TONIE_DIR)

    have = set() if (a.neu or a.trocken) else existing_icons(dst)
    C = load_tonies()

    plan = {}  # rel-Bildpfad (ohne icons_p/) -> (pic-url oder None, Name fuer Initialen)
    series_pic = {}
    n = {"Bild": 0, "Serienbild": 0, "Initialen": 0}
    for r in rel:
        kind, pic = match(r, C)
        folder = r.rsplit("/", 1)[0]
        n["Bild" if kind == "episode" else "Serienbild" if kind else "Initialen"] += 1
        if kind == "episode":
            series_pic.setdefault(folder, pic)
        plan[r[:-4] + ".fxbm"] = (pic, folder.split("/")[-1])
        if a.trocken:
            say(("OK   " if kind == "episode" else "SERIE" if kind else "---  "), r)
    # Ordnerbild (_series) = erstes Folgenbild im Ordner; Serie ohne eigene Folgen
    # bekommt das Bild aus einem ihrer Unterordner.
    folders = {r.rsplit("/", 1)[0] for r in rel} | {r.split("/")[0] for r in rel}
    for folder in sorted(folders):
        pic = series_pic.get(folder)
        if not pic and "/" not in folder:
            pic = next((p for f, p in sorted(series_pic.items()) if f.startswith(folder + "/")), None)
        plan[folder + "/_series.fxbm"] = (pic, folder.split("/")[-1])
    say("Treffer:", n)
    if a.trocken:
        return

    todo = {k: v for k, v in plan.items() if k not in have}
    say(len(todo), "Bilder zu schreiben (", len(plan) - len(todo), "schon da )")
    urls = sorted({v[0] for v in todo.values() if v[0]})
    say("Lade", len(urls), "Bilder ...")
    with ThreadPoolExecutor(8) as ex:
        raws = dict(zip(urls, ex.map(fetch, urls)))
    icons = {}
    for u, raw in raws.items():
        try:
            icons[u] = render(raw) if raw else None
        except Exception:
            icons[u] = None

    made = set()

    def mkdirs(path):
        parts = path.split("/")
        for i in range(1, len(parts) + 1):
            p = "/".join(parts[:i])
            if p not in made:
                dst.mkdir(ICON_DIR + ("/" + p if p else ""))
                made.add(p)

    if not a.out:
        dst.mkdir("/ext/apps_data/toniekids")
    dst.mkdir(ICON_DIR)
    made.add("")
    for i, (k, (pic, name)) in enumerate(sorted(todo.items()), 1):
        data = icons.get(pic) if pic else None
        if not data:
            data = fallback(name)
        mkdirs(k.rsplit("/", 1)[0])
        dst.write(ICON_DIR + "/" + k, data)
        if i % 25 == 0 or i == len(todo):
            say("  %d/%d geschrieben" % (i, len(todo)))
    if isinstance(src, FlipperCLI):
        src.close()
    say("Fertig! App neu starten, dann sind die Bilder da.")


if __name__ == "__main__":
    main()
