#!/bin/bash
# kt.sh: small helpers for testing on several tablets at once (source it): every function takes the serial first.
#   kshot <serial> <file.png>        screenshot (landscape)
#   kstart <serial> <Activity> [extras...]   bring an activity to front (clear-top)
#   kstat <serial> [n]               last n tafelstat lines
#   kcrash <serial>                  crashes since the log was cleared
#   ktap <serial> x y                tap in landscape screen pixels (1280x800)
export PATH=$PATH:$HOME/Library/Android/sdk/platform-tools
kshot() { adb -s "$1" shell screencap -p /sdcard/t.png && adb -s "$1" pull /sdcard/t.png "$2" >/dev/null 2>&1 && sips -r 90 "$2" >/dev/null 2>&1; }
kstart() { local s="$1" a="$2"; shift 2; adb -s "$s" shell am start --activity-clear-top -n "com.femi.tafel/com.femi.tafel.$a" "$@" >/dev/null; }
kstat() { adb -s "$1" logcat -d -s tafelstat:I | tail -"${2:-2}" | cut -c19-; }
kcrash() { adb -s "$1" logcat -d | grep -E "FATAL|E/AndroidRuntime|signal [0-9]+ \(SIG|Abort message|ANR in com.femi" | head -20; }
ktap() { adb -s "$1" shell input tap "$2" "$3"; }
