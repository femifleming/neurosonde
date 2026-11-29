# factory presets for tantri (3) and oneirophone (4): python3 tests/mkpresets_tn_on.py
import json, os

T = {
    "yaman evening": {"scale": 0, "sa": 138.59, "k_on": 0, "n_on": 1, "n_mode": 0, "s_jawari": 0.7, "s_meend": 500},
    "bhairav dawn": {"scale": 1, "sa": 146.83, "n_on": 1, "n_mode": 1, "n_voicing": 1, "s_gamak": 0.5, "room": 0.6},
    "teentaal practice": {"scale": 0, "k_on": 1, "k_taal": 0, "k_div": 1, "k_fill": 0.4, "n_on": 1},
    "jhaptaal + kafi": {"scale": 4, "sa": 155.56, "k_on": 1, "k_taal": 1, "k_fill": 0.25, "t_dayan": 1},
    "malkauns night": {"scale": 11, "sa": 130.81, "s_jawari": 0.9, "s_taraf": 0.75, "n_jawari": 0.95, "room": 0.7, "s_room": 0.4},
    "tanpura drone only": {"n_on": 1, "n_mode": 1, "n_voicing": 1, "n_level": 0.8, "k_on": 0, "n_bow": 1.0},
    "dadra + bhupali": {"scale": 12, "k_on": 1, "k_taal": 4, "k_div": 1, "k_human": 0.5},
    "light on cpu": {"s_voices": 3, "s_quality": 0.25, "n_quality": 0.25, "n_on": 0},
}
O = {
    "difftone 400 · 1200": {"mode": 0, "qdt": 400, "cdt": 1200, "keytarget": 1, "hold": 0},
    "sensations of tone vii": {"mode": 6, "keytarget": 1, "cavern": 0.3},
    "three-tone chord": {"mode": 4, "qdt": 300, "cdt": 900, "c3": 250, "keytarget": 1},
    "dp spectrum comb": {"mode": 5, "qdt": 180, "f1": 1500, "partials": 8, "spread": 0.6},
    "dream night": {"mode": 0, "hold": 1, "dreamdepth": 0.8, "dreamcycle": 180, "cavern": 0.35, "drift": 0.3},
    "pulsation probe": {"mode": 0, "pulse": 1, "pulsems": 120, "probe": 0.5, "probetarget": 0},
    "beating cluster": {"mode": 1, "ratio": 1.22, "cluster": 4, "clusterhz": 3, "keytarget": 4},
    "masked caves": {"mode": 0, "mask": 0.4, "masklo": 250, "maskhi": 1200, "cavern": 0.6, "cavernsize": 0.95, "blurmix": 0.3},
}
root = os.path.join(os.path.dirname(__file__), "..", "assets", "presets")
for mod, d in ((3, T), (4, O)):
    os.makedirs(os.path.join(root, str(mod)), exist_ok=True)
    for name, p in d.items():
        with open(os.path.join(root, str(mod), name + ".json"), "w") as f:
            f.write(json.dumps({"name": name, "params": p}, indent=1, ensure_ascii=False))
print("ok")
