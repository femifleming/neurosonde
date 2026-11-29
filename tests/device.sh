#!/bin/bash
# On-device test of one screen. Several builders share ONE tablet, so everything runs under a lock.
#   tests/device.sh <apk> <ActivityClass e.g. apps.GrainfieldActivity> <seconds> <shot.png> [input-script]
# input-script: lines of `adb shell input ...` arguments run after launch, e.g.
#   tap 400 300            swipe 100 400 900 400 800        sleep 2        text hello
# Coordinates are LANDSCAPE screen pixels (1280x800); they're mapped to the panel automatically.
# Prints: install result, crashes (FATAL/AndroidRuntime/tafel native aborts), the tafelstat lines (cpu, peaks).
set -u
APK="$1"; ACT="$2"; SECS="${3:-8}"; SHOT="${4:-/dev/null}"; SCRIPT="${5:-}"
LOCK=/tmp/tafel-device${ANDROID_SERIAL:+-$ANDROID_SERIAL}.lock
# wait for the lock as long as it takes; never run without it, never remove someone else's
until mkdir "$LOCK" 2>/dev/null; do
  # a lock older than 20 min is stale (its owner died): take it over
  if [ -n "$(find "$LOCK" -maxdepth 0 -mmin +20 2>/dev/null)" ]; then rmdir "$LOCK" 2>/dev/null; fi
  sleep 1
done
trap 'rmdir "$LOCK" 2>/dev/null' EXIT
adb shell input keyevent 224 >/dev/null 2>&1   # wake
adb install -r "$APK" 2>&1 | tail -1
adb logcat -c
adb shell am force-stop com.femi.tafel
adb shell am start -n "com.femi.tafel/com.femi.tafel.$ACT" >/dev/null
sleep 3
if [ -n "$SCRIPT" ] && [ -f "$SCRIPT" ]; then
  while read -r cmd a b c d e <&3; do
    [ -z "$cmd" ] && continue
    case "$cmd" in
      \#*) ;;
      sleep) sleep "$a" ;;
      tap) adb shell input tap "$a" "$b" < /dev/null ;;
      swipe) adb shell input swipe "$a" "$b" "$c" "$d" "${e:-300}" < /dev/null ;;
      text) adb shell input text "$a" < /dev/null ;;
      key) adb shell input keyevent "$a" < /dev/null ;;
      # play <url>: start that stream in the Tap, then come back to the screen under test (with --ez solo true,
      # which screens may use to switch the other apps off so their own cost can be read)
      play) adb shell am start -n com.femi.tafel/com.femi.tafel.TapActivity --es play "$a" < /dev/null >/dev/null; sleep 6
            adb shell am start -n "com.femi.tafel/com.femi.tafel.$ACT" --ez solo true < /dev/null >/dev/null; sleep 2 ;;
      shell) adb shell "$a $b $c $d $e" < /dev/null ;;
      start) adb shell am start --activity-clear-top -n "com.femi.tafel/com.femi.tafel.$a" < /dev/null >/dev/null ;;
      shot) adb shell screencap -p /sdcard/t.png < /dev/null; adb pull /sdcard/t.png "$a" >/dev/null 2>&1; sips -r 90 "$a" >/dev/null 2>&1 ;;
    esac
  done 3< "$SCRIPT"
fi
sleep "$SECS"
adb shell screencap -p /sdcard/t.png; adb pull /sdcard/t.png "$SHOT" >/dev/null 2>&1; sips -r 90 "$SHOT" >/dev/null 2>&1
echo "--- crashes"
adb logcat -d | grep -E "FATAL|AndroidRuntime: (java|Caused)|E/AndroidRuntime|signal [0-9]+ \(SIG|Abort message|tafel.*error" | head -20
echo "--- stats"
adb logcat -d -s tafelstat:I | tail -6
