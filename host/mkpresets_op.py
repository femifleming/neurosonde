# writes assets/presets/7/*.json (openprocess factory mixes): python3 host/mkpresets_op.py
# a mix = the play area: up to 24 sounds (cell 0..63 = row*8+col of the browser, 64 = live tap)
import json, os, random
d = 'assets/presets/7'
os.makedirs(d, exist_ok=True)
FX = {"none": -1, "inout": 0, "in": 1, "out": 2, "mute": 3, "solo": 4, "freeze": 5}

def mix(items, **g):
    p = dict(g)
    for k in range(24):
        n = k + 1
        if k < len(items):
            cell, x, y, s, e, fx = items[k]
            p.update({f"i{n}c": cell, f"i{n}x": x, f"i{n}y": y, f"i{n}s": s, f"i{n}e": e, f"i{n}f": FX[fx]})
        else:
            p.update({f"i{n}c": -1, f"i{n}f": -1, f"i{n}s": 0, f"i{n}e": 1, f"i{n}x": 0.5, f"i{n}y": 0.7})
    return p

P = {
    "three loops": mix([(0, .3, .6, 0, 1, "none"), (35, .7, .55, 0, 1, "none"), (42, .5, .5, 0, 1, "none")]),
    "broken disc": mix([(24, .2, .7, .1, .4, "none"), (27, .8, .65, 0, 1, "none"), (57, .5, .6, .3, .6, "inout"), (12, .4, .45, 0, 1, "none")]),
    "glass rain": mix([(32, .15, .7, 0, 1, "none"), (33, .45, .6, .2, .7, "none"), (36, .75, .65, 0, 1, "in"), (38, .9, .5, .5, 1, "none"), (44, .5, .4, 0, 1, "none")]),
    "feedback hall": mix([(16, .3, .7, 0, 1, "none"), (19, .7, .7, 0, 1, "none"), (21, .5, .55, 0, 1, "freeze")], speed=0.75),
    "cd skipping": mix([(56, .2, .75, 0, 1, "none"), (59, .5, .7, .2, .5, "none"), (61, .8, .75, 0, 1, "none"), (26, .5, .5, 0, .3, "none")]),
    "low and slow": mix([(40, .5, .8, 0, 1, "none"), (45, .3, .6, 0, 1, "inout"), (2, .7, .45, 0, 1, "none")], speed=0.5),
    "noise weather": mix([(48, .2, .6, 0, 1, "none"), (51, .8, .6, 0, 1, "none"), (54, .5, .5, 0, 1, "freeze"), (34, .5, .35, 0, 1, "none")]),
    "tap inside": mix([(64, .5, .7, 0, 1, "none"), (5, .2, .45, 0, 1, "none"), (37, .8, .45, 0, 1, "none")]),
    "frozen tap": mix([(64, .5, .75, 0, 1, "freeze"), (42, .5, .4, 0, 1, "none")], fzmode=1, fzscan=0.4),
    "organ ladder": mix([(c, .1 + c * .11, .45 + (c % 3) * .12, 0, 1, "none") for c in range(0, 8)]),
    "guitar loops": mix([(8 + c, .15 + c * .1, .5 + (c % 2) * .15, (c % 4) * .15, 1, "none") for c in range(0, 8)]),
}
for n, v in P.items():
    with open(os.path.join(d, n + ".json"), "w") as f:
        json.dump({"name": n, "params": v}, f, indent=1)
print(len(P), "mixes")
