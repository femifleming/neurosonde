#!/bin/bash
# Dropout test on the device: a patch of apps + held chords + radio in the Tap, xruns counted per interval.
#   tests/glitch.sh <apk> "<power list>" <seconds> [label]
APK="$1"; PW="$2"; SECS="${3:-120}"; LABEL="${4:-$PW}"; LOCK=/tmp/tafel-device${ANDROID_SERIAL:+-$ANDROID_SERIAL}.lock
until mkdir "$LOCK" 2>/dev/null; do [ -n "$(find "$LOCK" -maxdepth 0 -mmin +20 2>/dev/null)" ] && rmdir "$LOCK"; sleep 1; done
trap 'rmdir "$LOCK" 2>/dev/null' EXIT
adb install -r "$APK" | tail -1 >/dev/null
adb shell am force-stop com.femi.tafel; adb shell rm -f /sdcard/Tafel/session.json
adb shell am start -n com.femi.tafel/.TapActivity --es play http://ice1.somafm.com/groovesalad-128-mp3 >/dev/null; sleep 8
adb logcat -c
adb shell "am start -n com.femi.tafel/.HomeActivity --es power '$PW' --ez chord true" >/dev/null
adb shell am start -n com.femi.tafel/.HomeActivity --es setparam 13:run:1 >/dev/null; adb shell am start -n com.femi.tafel/.HomeActivity --es setparam 11:run:1 >/dev/null
adb shell am start -n com.femi.tafel/.SystemActivity >/dev/null
sleep 30; x0=$(adb logcat -d -s tafelstat:I | grep "cpu=" | tail -1 | grep -oE "xruns=[0-9]+" | cut -d= -f2)
sleep "$SECS"; l=$(adb logcat -d -s tafelstat:I | grep "cpu=" | tail -1)
x1=$(echo "$l" | grep -oE "xruns=[0-9]+" | cut -d= -f2)
echo "$LABEL: after settling 30 s, dropouts in the next ${SECS}s = $((x1-x0)) (first 30 s: $x0)  $(echo "$l" | grep -oE " cpu=[0-9.]+|quality=[0-9.]+| on=[0-9]+" | tr '\n' ' ')"
adb logcat -d | grep -E "FATAL|signal [0-9]+ \(SIG" | head -3
adb shell am start -n com.femi.tafel/.HomeActivity --ez alloff true >/dev/null
