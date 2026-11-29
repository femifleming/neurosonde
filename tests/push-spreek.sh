#!/bin/bash
# Put the rendered Spreekbuis voice bank (tools/render.sh in ~/spreek) on the tablet, for the lessons you choose.
# Without it the tablet speaks every item with the built-in Klatt voice; with it, loop / wolk / keys use the recordings.
#   tests/push-spreek.sh [--female] [--units 1-6]      (default: all 36 lessons, the man's voice)
# Each clip becomes 22.05 kHz mono 16-bit (about 44 KB a second); the full bank is ~150 MB on the sdcard, one lesson
# ~2-5 MB. Only the lesson being played is loaded into memory.
set -e
SRC="$HOME/Library/Application Support/Spreekbuis/voice"
DST=/sdcard/Tafel/Spreekbuis/voice
UNITS="0-36"
while [ $# -gt 0 ]; do
  case "$1" in
    --female) SRC="$SRC-female"; DST="$DST-female" ;;
    --units) UNITS="$2"; shift ;;
  esac
  shift
done
[ -f "$SRC/manifest.json" ] || { echo "no rendered bank at $SRC (run tools/render.sh in ~/spreek)"; exit 1; }
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
python3 - "$SRC" "$WORK" "$UNITS" <<'PY'
import json, os, subprocess, sys
src, work, units = sys.argv[1], sys.argv[2], sys.argv[3]
lo, hi = (int(x) for x in units.split("-")) if "-" in units else (int(units), int(units))
m = json.load(open(os.path.join(src, "manifest.json"), encoding="utf-8"))
rate = m.get("rate", 48000)
os.makedirs(os.path.join(work, "nl"), exist_ok=True)
os.makedirs(os.path.join(work, "en"), exist_ok=True)
lines, n = [], 0
for it in m["items"]:
    if not (lo <= int(it.get("unit", 0)) <= hi) or it.get("kind") == "t":
        continue
    fid = os.path.splitext(os.path.basename(it["file"]))[0]
    for key, sub in (("file", "nl"), ("en_file", "en")):
        f = it.get(key)
        if not f or not os.path.exists(os.path.join(src, f)):
            continue
        subprocess.run(["afconvert", "-f", "WAVE", "-d", "LEI16@22050", "-c", "1", os.path.join(src, f),
                        os.path.join(work, sub, fid + ".wav")], check=True)
    ons = [str(int(round(o * 22050 / rate))) for o in it.get("onsets", [0])]
    lines.append(fid + "\t" + ",".join(ons))
    n += 1
open(os.path.join(work, "onsets.tsv"), "w").write("\n".join(lines) + "\n")
print("items:", n)
PY
echo "pushing $(du -sh "$WORK" | cut -f1) to $DST"
adb shell mkdir -p "$DST/nl" "$DST/en"
adb push "$WORK/nl/." "$DST/nl/" >/dev/null
adb push "$WORK/en/." "$DST/en/" >/dev/null
# onsets.tsv last: the tablet switches to the recordings when it appears (next lesson change or restart)
adb push "$WORK/onsets.tsv" "$DST/onsets.tsv" >/dev/null
echo "done. Remove with: adb shell rm -r $DST"
