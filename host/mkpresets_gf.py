#!/usr/bin/env python3
# writes Grainfield's factory presets to assets/presets/2 (run from the repo root)
import json, os
P = {
 "cloud": {},
 "glass rain": {"rate":6,"size":18,"sizespread":0.6,"pitch":12,"pitchspread":200,"panspread":1,"rvbmix":0.45,"rvbsize":0.8,"shape":3},
 "octave halo": {"quant":1,"pitchspread":1200,"reverse":0.3,"size":260,"rate":35,"rvbmix":0.5,"rvbsize":0.85,"panspread":0.9},
 "tape smear": {"mainfb":0.45,"size":420,"rate":110,"sizespread":0.4,"posspread":0.2,"shape":1,"dlymode":1,"dlytime":620,"dlyfb":0.45,"dlylevel":0.35},
 "clock stutter": {"sync":3,"size":70,"shape":3,"posspread":0.0,"rvbmix":0.1,"dlymode":2,"dlytime":250,"dlyfb":0.35},
 "frozen choir": {"fz_move":2,"fz_rate":0.25,"fz_depth":24,"fz_ether":0.55,"fz_release":4.0,"fz_attack":0.6,"fz_pitch2":7,"fz_pitch3":12,"fz_pitch4":-12,"fz_shimmer":0.3,"rvbmix":0.45,"dry":0.2},
 "spectral dust": {"fz_move":4,"fz_rate":0.6,"fz_depth":40,"fz_ether":0.2,"fz_shimmer":0.6,"rate":8,"size":25,"pitchspread":700,"panspread":1},
 "reverse river": {"reverse":0.9,"size":600,"rate":90,"lfodepth":0.4,"lfospeed":0.05,"rvbmix":0.4,"quant":3,"pitchspread":700},
 "minor triads": {"quant":5,"pitchspread":1200,"rate":20,"size":180,"scale":2,"rvbmix":0.35},
 "drone bed": {"drone":1,"dronepitch":43,"size":700,"rate":60,"sizespread":0.5,"posspread":0.3,"rvbmix":0.55,"rvbsize":0.9,"attack":2.0,"release":4.0},
}
d = "assets/presets/2"
os.makedirs(d, exist_ok=True)
for n, p in P.items():
    with open(os.path.join(d, n + ".json"), "w") as f:
        json.dump({"name": n, "params": p}, f, indent=1)
print(len(P), "presets")
