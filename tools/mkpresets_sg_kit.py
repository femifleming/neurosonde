# factory presets for soundgrain (5) and kt1 (13): python3 tools/mkpresets_sg_kit.py (from the repo root)
import json, os

os.makedirs("assets/presets/13", exist_ok=True)
os.makedirs("assets/presets/5", exist_ok=True)
# faltung's kt1 factory kits (models + swing); the screen also loads the matching pattern
kits = {"a3 tok": ([0, 0, 2, 0, 1, 0, 0, 0], 0.56), "perlon shuffle": ([1, 2, 0, 0, 1, 1, 0, 2], 0.62),
        "bucharest": ([0, 3, 2, 1, 1, 3, 1, 0], 0.53), "empty": ([0, 0, 2, 0, 1, 0, 0, 0], 0.54)}
for n, (m, sw) in kits.items():
    p = {"swing": sw}
    for i, x in enumerate(m):
        p["v%d_model" % (i + 1)] = x
    json.dump({"name": n, "params": p}, open("assets/presets/13/%s.json" % n, "w"), indent=1)

sg = {
    "glass rain": {"density": 60, "size": 45, "spray": 0.08, "pjitter": 0.15, "ytarget": 0, "ydepth": 0.7, "scale": 6, "speed": 12, "width": 0.3, "variation": 0.8, "spread": 0.8, "cutoff": 16000},
    "slow cloud": {"density": 12, "size": 600, "spray": 0.15, "pjitter": 0.02, "ytarget": 5, "ydepth": 0.8, "speed": 60, "width": 0.15, "variation": 0.2, "spread": 0.6, "cutoff": 20000},
    "tape scrub": {"density": 40, "size": 90, "spray": 0.0, "pjitter": 0.0, "ytarget": 0, "ydepth": 0.25, "speed": 8, "width": 0.0, "reverse": 0.0, "spread": 0.2, "xpan": 0.6},
    "backwards choir": {"density": 20, "size": 350, "spray": 0.05, "pjitter": 0.05, "ytarget": 0, "ydepth": 0.5, "scale": 3, "reverse": 0.8, "speed": 30, "spread": 0.7},
    "dust": {"density": 90, "size": 15, "spray": 0.4, "pjitter": 0.6, "ytarget": 3, "ydepth": 1.0, "speed": 20, "width": 0.6, "variation": 0.9, "spread": 1.0, "cutoff": 9000},
}
for n, p in sg.items():
    json.dump({"name": n, "params": p}, open("assets/presets/5/%s.json" % n, "w"), indent=1)
