import json, re, sys
from rapidfuzz import fuzz
base = sys.argv[1]
d = [x for x in json.load(open(base + "/dl/tonies.json", encoding="utf-8")) if x.get("language") == "de-de" and x.get("pic")]
def norm(s):
    s = (s or "").lower()
    for a, b in (("ä","ae"),("ö","oe"),("ü","ue"),("ß","ss")): s = s.replace(a, b)
    return re.sub(r"[^a-z0-9]+", " ", s).strip()
C = [(norm(x.get("series")), norm(x.get("episodes")), norm(x.get("title")), x["pic"]) for x in d]
res = {}; stats = {"episode": 0, "series": 0, "none": 0}; weak = []
for line in open(base + "/flipper_nfc.txt", encoding="utf-8"):
    p = line.strip()
    if not p: continue
    rel = p[len("/ext/nfc/Toniebox Figuren/"):]
    parts = rel[:-4].split("/")
    ser = norm(parts[-2]) if len(parts) > 1 else ""
    fn = norm(parts[-1])
    ep = fn[len(ser):].strip() if ser and fn.startswith(ser) else fn
    sc = [c for c in C if ser and (fuzz.partial_ratio(ser, c[0]) >= 85 or ser in c[2])]
    best = (0, None, "")
    for s_, e, t, pic in sc:
        r = max(fuzz.token_sort_ratio(ep, e), fuzz.token_set_ratio(fn, t) - 5)
        if r > best[0]: best = (r, pic, t)
    if best[0] >= 83:
        res[rel] = {"pic": best[1], "kind": "episode", "score": best[0], "match": best[2]}; stats["episode"] += 1
        if best[0] < 88: weak.append((round(best[0]), rel, best[2]))
    elif sc:
        res[rel] = {"pic": sc[0][3], "kind": "series", "match": sc[0][2]}; stats["series"] += 1
    else:
        stats["none"] += 1; print("NONE", rel)
json.dump(res, open(base + "/matches.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print(stats)
for w in sorted(weak)[:25]: print("WEAK", w)
