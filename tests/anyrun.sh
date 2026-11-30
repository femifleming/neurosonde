#!/bin/bash
# Run the stress phases on whichever tablet is connected (cables that drop, flat batteries): one phase at a time,
# on a tablet with battery >= MINBAT (or any if none is), with a per-phase timeout; a phase that loses its tablet
# is retried on the next one. Summary in tests/out/anyrun.txt.   tests/anyrun.sh [apk] [soak minutes] [phases]
APK="${1:-build/tafel.apk}"; MIN="${2:-10}"; PHASES="${3:-abcdef}"; MINBAT=${MINBAT:-8}
OUT=tests/out/anyrun.txt; mkdir -p tests/out; : > "$OUT"
pick() {
  local best="" bl=-1
  for s in $(adb devices | awk 'NR>1 && $2=="device"{print $1}'); do
    l=$(adb -s "$s" shell dumpsys battery 2>/dev/null | grep -m1 -E '^  level' | grep -oE '[0-9]+')
    [ -n "$l" ] && [ "$l" -gt "$bl" ] && { bl=$l; best=$s; }
  done
  [ -n "$best" ] && [ "$bl" -ge "$MINBAT" ] && echo "$best" && return
  [ -n "$best" ] && [ -n "$FORCE" ] && echo "$best"
}
for ph in $(echo "$PHASES" | grep -o .); do
  for try in 1 2 3 4 5 6; do
    s=""; while [ -z "$s" ]; do s=$(pick); [ -z "$s" ] && sleep 20; done
    tmo=$([ "$ph" = c ] && echo $(( (MIN + 8) * 60 )) || echo 1500)
    echo "[$(date +%T)] phase $ph on $s (try $try)" | tee -a "$OUT"
    ANDROID_SERIAL=$s adb -s $s shell input keyevent 224 >/dev/null 2>&1
    ANDROID_SERIAL=$s timeout $tmo tests/stress.sh "$APK" "$MIN" "$ph" > tests/out/anyrun-$ph-$s.txt 2>&1
    rc=$?
    grep -E "RESULT" tests/out/anyrun-$ph-$s.txt | sed "s/^/  [$s] /" | tee -a "$OUT"
    if adb devices | grep -q "^$s\s*device" && [ $rc -ne 124 ]; then break; fi
    echo "  phase $ph lost its tablet (rc $rc) - retrying" | tee -a "$OUT"
  done
done
echo "[$(date +%T)] done" | tee -a "$OUT"
