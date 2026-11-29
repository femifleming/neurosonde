# factory presets for spreekbuis (14): python3 tests/mkpresets_spreek.py
import json, os

P = {
    "spraakmaker": {"spraak_on": 1, "trig": 0, "rate": 5, "source": 0, "lang": 1, "engine": 0, "keys": 5},
    "markov in het engels": {"spraak_on": 1, "source": 3, "lang": 0, "rate": 6, "inton": 0.7, "dlymix": 0.25, "revmix": 0.25},
    "les 1 · luister en herhaal": {"spraak_on": 1, "loop_on": 1, "loop_unit": 1, "loop_set": 0, "loop_gap": 1, "loop_whisper": 1,
                                   "loop_echo": 1, "trig": 1, "rate": 0, "source": 6},
    "woordenwolk": {"spraak_on": 0, "cloud_on": 1, "cloud_density": 14, "cloud_size": 260, "cloud_scatter": 0.8, "cloud_whisper": 0.3,
                    "space": 0.5, "keys": 0},
    "klinkerorgel": {"spraak_on": 0, "vowel_on": 1, "vowel_src": 0, "vowel_glide": 1, "vowel_rate": 0.25, "keys": 1, "space": 0.4},
    "tap door de klinker": {"spraak_on": 0, "vowel_on": 1, "vowel_src": 2, "vowel_level": 1.0, "keys": 1},
    "vosinger koor": {"spraak_on": 1, "engine": 2, "poly": 4, "chord": 8, "trig": 1, "keys": 5, "revmix": 0.35, "revsize": 0.8},
    "vocoder op de tap": {"spraak_on": 1, "engine": 1, "bands": 18, "rate": 4, "source": 3, "lang": 1},
    "zachte g": {"g_on": 1, "g_soft": 0.9, "g_voice": 0.7, "keys": 2, "spraak_on": 0},
    "harde g": {"g_on": 1, "g_soft": 0.0, "g_rasp": 0.8, "keys": 2, "spraak_on": 0},
    "robot radio": {"spraak_on": 1, "bits": 6, "down": 4, "dlymix": 0.35, "dlyfb": 0.55, "width": 0.8, "source": 4, "speed": 0.65},
    "alles door de fx": {"loop_on": 1, "cloud_on": 1, "cloud_density": 6, "spraak_on": 1, "trig": 1, "loop_echo": 1, "fx_src": 1,
                         "bits": 9, "down": 3, "dlymix": 0.3, "dlyfb": 0.5, "width": 0.7, "revmix": 0.2, "space": 0.1},
}
d = os.path.join(os.path.dirname(__file__), "..", "assets", "presets", "14")
os.makedirs(d, exist_ok=True)
for name, p in P.items():
    with open(os.path.join(d, name.replace("/", "-") + ".json"), "w") as f:
        f.write(json.dumps({"name": name, "params": p}, indent=1, ensure_ascii=False))
print("ok")
