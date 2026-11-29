# writes assets/presets/1/*.json (Partials factory sounds). Run from the repo root.
import json, math, os

def harm(i): return i + 1 if i < 32 else 32 * 4 ** ((i - 31) / 16)
def bars(fn): return [round(math.sqrt(max(0, min(1, fn(harm(i), i)))), 4) for i in range(48)]

saw = lambda h, i: 1 / h
sq = lambda h, i: (1 / h if round(h) % 2 == 1 else 0) if i < 32 else 0.5 / h
tri = lambda h, i: (1 / (h * h) if round(h) % 2 == 1 else 0) if i < 32 else 0
sine = lambda h, i: 1 if i == 0 else 0
organ = lambda h, i: 0.7 / math.sqrt(h) if round(h) in (1, 2, 3, 4, 6, 8, 16) and i < 32 else 0
bell = lambda h, i: (1 if round(h) == 1 else 0) + (0.6 if abs(h - 2.76) < 0.6 or abs(h - 5.4) < 0.6 or abs(h - 8.9) < 0.8 else 0) + 0.02 / h
def vowel(f1, f2, f3=2600, base=150):
    return lambda h, i: 0.25 / h + math.exp(-((h * base - f1) / 160) ** 2) + 0.7 * math.exp(-((h * base - f2) / 220) ** 2) + 0.3 * math.exp(-((h * base - f3) / 300) ** 2)
hollow = lambda h, i: (0.8 / h if round(h) % 3 != 0 else 0.05 / h)
glass = lambda h, i: (0.9 / math.sqrt(h) if round(h) in (1, 3, 5, 9, 13, 21) else 0.01 / h)

def P(name, a=saw, b=sq, **kw):
    d = {}
    for i, v in enumerate(bars(a)): d['a%d' % (i + 1)] = v
    for i, v in enumerate(bars(b)): d['b%d' % (i + 1)] = v
    d.update(kw)
    return name, d

S = 'as'
presets = [
    P("soft saw pad", saw, vowel(700, 1200), morph=0.25, ffreq=0.62, fres=0.25, fenv=0.15, aa=600, ad=1200, ar=1400, uni=3, unidet=0.35, unipan=0.8, chorus=0.35, rvmix=0.4, rvsize=0.8, vol=-6),
    P("glass organ", glass, organ, morph=0.4, ftype=1, ffreq=0.95, aa=8, ad=900, ar=500, rvmix=0.3, chorus=0.2, vol=-4, **{S: 0.85}),
    P("bell rain", bell, glass, morph=0.3, stretch=0.35, pluck=0.55, aa=1, ad=2400, ar=2500, dlmix=0.3, dltime=410, dlfb=0.5, rvmix=0.45, rvsize=0.85, vol=-5, **{S: 0.0}),
    P("vowel choir", vowel(700, 1200), vowel(400, 2000), morph=0.0, ytarget=0, uni=4, unidet=0.25, aa=350, ad=800, ar=1200, vibd=18, vibr=5.2, chorus=0.4, rvmix=0.45, rvsize=0.9, vol=-7),
    P("plucked harp", tri, saw, morph=0.5, pluck=0.8, ftype=1, ffreq=0.85, fenv=0.1, aa=1, ad=1800, ar=900, rvmix=0.3, vol=-3, **{S: 0.0}),
    P("phaser drift", saw, hollow, morph=0.5, phmix=0.85, phwidth=0.45, phspeed=0.35, ffreq=0.8, aa=200, ad=800, ar=900, uni=2, rvmix=0.3, vol=-5),
    P("stretched metal", sq, bell, morph=0.6, stretch=0.6, prism=0.3, pluck=0.4, ftype=9, ffreq=0.7, fwidth=0.65, fres=0.5, aa=2, ad=1500, ar=1500, rvmix=0.35, vol=-6, **{S: 0.2}),
    P("sub bass", saw, sine, morph=0.7, sub=0.6, ftype=2, ffreq=0.42, fres=0.35, fenv=0.3, fkb=0.6, fd=300, partials=32, aa=2, ad=500, ar=150, mono=1, glide=60, rvmix=0.0, chorus=0.0, voices=1, vol=-3, **{S: 0.8}),
    P("blur pad", hollow, vowel(500, 1500), morph=0.5, blur=0.7, blura=0.6, blurd=0.8, ftype=11, ffreq=0.6, fwidth=0.7, aa=900, ad=2000, ar=2500, uni=3, unidet=0.3, rvmix=0.5, rvsize=0.95, vol=-6),
    P("comb sweep", saw, saw, ftype=16, ffreq=0.5, fwidth=0.35, flfodepth=0.6, flforate=0.25, aa=10, ad=1000, ar=600, rvmix=0.25, vol=-5, **{S: 0.8}),
    P("drawn formant", saw, sq, ftype=17, ffreq=0.62, fwidth=0.45, fres=0.2, ytarget=1, aa=20, ad=800, ar=500, rvmix=0.3, vol=-5, **{S: 0.7}),
    P("resynth keys", saw, sq, rson=1, rsmix=1, rsspeed=1, rsloop=1, rspitch=0, aa=20, ad=900, ar=600, rvmix=0.25, vol=-3, **{S: 0.85}),
    P("resynth melody", saw, sq, rson=1, rsmix=1, rsspeed=1, rsloop=1, rspitch=1, mono=1, voices=1, aa=10, ar=400, rvmix=0.3, vol=-3, **{S: 1.0}),
]
os.makedirs('assets/presets/1', exist_ok=True)
for n, d in presets:
    with open('assets/presets/1/%s.json' % n, 'w') as f:
        json.dump({"name": n, "params": d}, f, indent=1)
print(len(presets), "presets")
