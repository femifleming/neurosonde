# writes assets/presets/10/*.json from the original ObliqSound presets (~/obliqsound/xl_presets.json, the
# user's own). Same parameter ids; the tablet ranges clamp a few (tone >= 40 Hz, odessa partials <= 64).
# Sampler squares 1-8 are the synthesised scenes; the recordings (9-26) map to square 9 = "your sound".
import json, os, re

SRC = os.path.expanduser('~/obliqsound/xl_presets.json')
mine = open('jni/mods/Obliq.cpp').read()
# name -> (min, max, def, int?) from the S(...) spec lines
spec = {}
for m in re.finditer(r'S\((\w+), "(\w+)", "[^"]*", ([-\d.f]+), ([-\d.f]+), ([-\d.f]+), (\w+),', mine):
    _, name, lo, hi, d, curve = m.groups()
    f = lambda x: float(x.rstrip('f'))
    spec[name] = (f(lo), f(hi), f(d), curve in ('INT', 'BOOL'))
DEF_PINS = [(1, 2, 0.18), (10, 12, 0.35), (5, 2, 0.25), (2, 4, 0.15), (9, 1, 0.006), (11, 2, 0.1), (14, 2, 0.2), (16, 11, 0.3)]

src = json.load(open(SRC))
os.makedirs('assets/presets/10', exist_ok=True)
n = 0
for pname, p in src.items():
    out = {}
    for name, (lo, hi, d, isint) in spec.items():
        if name in ('scene', 'octave', 'padx', 'pady', 'voices') or name.startswith('x'):
            continue
        v = p.get(name, d)
        v = max(min(lo, hi), min(max(lo, hi), float(v)))
        if isint: v = round(v)
        out[name] = round(v, 5)
    out['octave'] = -1 if p.get('OctDn', 0) > 0.5 else (1 if p.get('OctUp', 0) > 0.5 else 0)
    sq = [int(k[1:]) for k in p if re.fullmatch(r'S\d+', k) and p[k] > 0.5]
    scene = sq[0] if sq else 1
    out['scene'] = scene if scene <= 8 else 9
    for k in range(20):
        s, dd, a = DEF_PINS[k] if k < len(DEF_PINS) else (0, 0, 0)
        out['k%ds' % (k + 1)] = s; out['k%dd' % (k + 1)] = dd; out['k%da' % (k + 1)] = a
    name = pname.lower()
    if scene > 8: name += ' (load a sound)'
    with open('assets/presets/10/%s.json' % name.replace('/', '-'), 'w') as f:
        json.dump({"name": name, "params": out}, f, indent=1)
    n += 1
print(n, 'presets,', len(spec), 'params known')
