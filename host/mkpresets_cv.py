# writes assets/presets/6/*.json (convosolution factory presets): python3 host/mkpresets_cv.py
import json, os
d = 'assets/presets/6'
os.makedirs(d, exist_ok=True)
P = {
    "cathedral wash": {"a_room": 7, "b_room": 11, "xfade": 0.2, "dist": 0.8, "wet": 0.7, "dry": 0.5, "a_damp": 0.3, "quality": 2},
    "small and close": {"a_room": 8, "b_room": 0, "xfade": 0.0, "dist": 0.15, "wet": 0.45, "dry": 0.9, "quality": 0},
    "spring tank": {"a_room": 12, "b_room": 9, "xfade": 0.0, "dist": 0.5, "wet": 0.6, "dry": 0.8, "a_hpf": 180},
    "reverse bloom": {"a_room": 14, "b_room": 3, "a_reverse": 1, "xfade": 0.0, "dist": 0.7, "wet": 0.7, "dry": 0.7},
    "drifting rooms": {"a_room": 3, "b_room": 4, "l2shape": 5, "l2rate": 0.07, "l2_xfade": 0.6, "dist": 0.6, "wet": 0.6},
    "frozen chapel": {"a_room": 3, "b_room": 10, "freeze": 1, "dist": 0.9, "wet": 0.8, "dry": 0.3, "a_damp": 0.5},
    "metal dub": {"a_room": 15, "b_room": 13, "xfade": 0.3, "a_predelay": 330, "wet": 0.6, "dry": 0.8, "a_hpf": 250, "tilt": -0.3},
    "lorenz pitch": {"a_room": 10, "b_room": 6, "l3shape": 6, "l3rate": 0.12, "l3_pitch": 0.35, "l1_width": 0.5, "wet": 0.6, "slew": 0.3},
    "gated stab": {"a_room": 13, "b_room": 8, "wet": 0.65, "dry": 0.85, "a_release": 0.6},
    "tunnel walk": {"a_room": 4, "b_room": 5, "l1shape": 1, "l1rate": 0.03, "l1_xfade": 0.9, "l1_predelay": 0.15, "dist": 0.6, "wet": 0.6},
}
for n, v in P.items():
    with open(os.path.join(d, n + ".json"), "w") as f:
        json.dump({"name": n, "params": v}, f, indent=1)
print(len(P), "presets")
