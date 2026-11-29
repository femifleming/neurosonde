# Spreekbuis course items for the tablet: ~/spreek/data/items.json -> assets/spreek/items.tsv
# (kind, unit, id, nl, en per line; id = FNV-1a 64 of the key, the file name a rendered voice bank uses).
#   python3 tests/mk-spreek-assets.py
import json, os

src = os.path.expanduser("~/spreek/data/items.json")
dst = os.path.join(os.path.dirname(__file__), "..", "assets", "spreek", "items.tsv")

def fnv(key):
    h = 0xcbf29ce484222325
    for b in key.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return "%016x" % h

items = json.load(open(src, encoding="utf-8"))
n = 0
with open(dst, "w", encoding="utf-8") as f:
    for it in items:
        kind = it.get("kind", "")
        if kind == "t":
            continue  # story lines: only with a rendered bank
        nl, en, key = it.get("nl", ""), it.get("en", ""), it.get("key", "")
        if not nl or not key:
            continue
        clean = lambda s: s.replace("\t", " ").replace("\n", " ")
        f.write("%s\t%d\t%s\t%s\t%s\n" % (kind, int(it.get("unit", 0)), fnv(key), clean(nl), clean(en)))
        n += 1
print("items:", n)
