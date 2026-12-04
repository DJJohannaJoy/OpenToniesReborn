# Bilder fuer OpenToniesReborn: 64x80, Kontur + Atkinson (Verfahren aus OpenTonies tools/gen4.py, MIT)
import os, sys, json, io, hashlib, time, urllib.request
from concurrent.futures import ThreadPoolExecutor
from PIL import Image, ImageOps, ImageChops, ImageDraw, ImageFont, ImageFilter
base = sys.argv[1]; W, H = 64, 80
CACHE = os.path.join(base, "dl", "cache"); OUT = os.path.join(base, "out", "icons_p"); os.makedirs(CACHE, exist_ok=True)
M = json.load(open(os.path.join(base, "matches.json"), encoding="utf-8"))
def fetch(url):
    cp = os.path.join(CACHE, hashlib.md5(url.encode()).hexdigest())
    if os.path.exists(cp): return open(cp, "rb").read()
    for a in range(3):
        try:
            data = urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"}), timeout=20).read()
            open(cp, "wb").write(data); return data
        except Exception: time.sleep(0.5)
    return None
def autocrop(rgb, thr=18):
    g = rgb.convert("L"); diff = ImageChops.difference(g, Image.new("L", g.size, 255)); bb = diff.point(lambda p: 255 if p > thr else 0).getbbox()
    if bb: x0, y0, x1, y1 = bb; return rgb.crop((max(0, x0-2), max(0, y0-2), min(rgb.width, x1+2), min(rgb.height, y1+2)))
    return rgb
def atkinson(g):
    w, h = g.size; a = [float(v) for v in g.getdata()]
    for y in range(h):
        for x in range(w):
            i = y*w+x; old = a[i]; new = 255.0 if old > 110 else 0.0; a[i] = new; e = (old-new)/8.0
            for dx, dy in ((1,0),(2,0),(-1,1),(0,1),(1,1),(0,2)):
                nx, ny = x+dx, y+dy
                if 0 <= nx < w and 0 <= ny < h: a[ny*w+nx] += e
    o = Image.new("1", (w, h)); o.putdata([1 if v > 127 else 0 for v in a]); return o
def pack(bw):
    w, h = bw.size; px = bw.load(); out = bytearray([w, h])
    for y in range(h):
        for bxo in range((w+7)//8):
            b = 0
            for bit in range(8):
                x = bxo*8+bit
                if x < w and px[x, y] == 0: b |= 1 << bit
            out.append(b)
    return bytes(out)
def render(raw):
    im = Image.open(io.BytesIO(raw)).convert("RGBA"); bg = Image.new("RGBA", im.size, (255,255,255,255))
    rgb = Image.alpha_composite(bg, im).convert("RGB")
    r = autocrop(rgb).convert("L"); r.thumbnail((W, H), Image.LANCZOS)
    c = Image.new("L", (W, H), 255); c.paste(r, ((W-r.width)//2, (H-r.height)//2))
    mask = c.point(lambda p: 255 if p < 250 else 0)
    mask = mask.filter(ImageFilter.MinFilter(3)).filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.MinFilter(3))
    inner = atkinson(ImageOps.autocontrast(c, cutoff=3)); ring = ImageChops.subtract(mask, mask.filter(ImageFilter.MinFilter(3)))
    pm, pr, pi = mask.load(), ring.load(), inner.load(); out = Image.new("1", (W, H), 1); po = out.load()
    for y in range(H):
        for x in range(W):
            if pr[x, y] > 127 or (pm[x, y] > 127 and pi[x, y] == 0): po[x, y] = 0
    return pack(out)
def fallback(name):
    im = Image.new("L", (W, H), 255); d = ImageDraw.Draw(im); d.rounded_rectangle([1, 1, W-2, H-2], radius=6, outline=0, width=2)
    ini = "".join(w[0] for w in name.replace("-", " ").split()[:3]).upper() or "?"
    try: f = ImageFont.truetype("arialbd.ttf", 26)
    except Exception: f = ImageFont.load_default()
    bb = d.textbbox((0, 0), ini, font=f); d.text(((W-(bb[2]-bb[0]))//2-bb[0], (H-(bb[3]-bb[1]))//2-bb[1]), ini, font=f, fill=0)
    return pack(im.convert("1"))
def write(relbase, data):
    p = os.path.join(OUT, *relbase.split("/")) + ".fxbm"; os.makedirs(os.path.dirname(p), exist_ok=True); open(p, "wb").write(data)
urls = sorted({v["pic"] for v in M.values()})
with ThreadPoolExecutor(8) as ex: raws = dict(zip(urls, ex.map(fetch, urls)))
print("downloaded", sum(1 for v in raws.values() if v), "of", len(urls), flush=True)
icons = {}
for u, raw in raws.items():
    try: icons[u] = render(raw) if raw else None
    except Exception: icons[u] = None
allrel = [l.strip()[len("/ext/nfc/Toniebox Figuren/"):] for l in open(os.path.join(base, "flipper_nfc.txt"), encoding="utf-8") if l.strip()]
series_img = {}; n = {"bild": 0, "serienbild": 0, "initialen": 0}
for rel in allrel:
    folder = rel.rsplit("/", 1)[0] if "/" in rel else ""
    m = M.get(rel); data = icons.get(m["pic"]) if m else None
    if data and m["kind"] == "episode": series_img.setdefault(folder, data); n["bild"] += 1
    elif data: n["serienbild"] += 1
    else: data = fallback(folder.split("/")[-1] or rel); n["initialen"] += 1
    write(rel[:-4], data)
for folder in {r.rsplit("/", 1)[0] for r in allrel if "/" in r}:
    write(folder + "/_series", series_img.get(folder) or fallback(folder.split("/")[-1]))
print(n, "serien", len({r.rsplit('/',1)[0] for r in allrel if '/' in r}))
