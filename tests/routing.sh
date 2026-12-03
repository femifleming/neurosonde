#!/bin/bash
# Audio routing on the device: every scenario builds a patch (power / routes / held notes) through the test hooks,
# waits, then reads the per-app peaks from the tafelstat "mods" line and checks where the sound went.
#   tests/routing.sh [apk]          (holds /tmp/tafel-device.lock for the whole run)
APK="${1:-build/tafel.apk}"; LOCK=/tmp/tafel-device${ANDROID_SERIAL:+-$ANDROID_SERIAL}.lock
until mkdir "$LOCK" 2>/dev/null; do [ -n "$(find "$LOCK" -maxdepth 0 -mmin +20 2>/dev/null)" ] && rmdir "$LOCK"; sleep 1; done
trap 'rmdir "$LOCK" 2>/dev/null' EXIT
adb install -r "$APK" | tail -1
H="com.femi.tafel/.HomeActivity"
pass=0; fail=0
# loudest reading of app $2 over every stat line in the window (plucks and words decay)
peak() { echo "$1" | grep -oE " $2:[0-9.]+" | cut -d: -f2 | sort -g | tail -1; }
gt() { awk -v a="${1:-0}" -v b="$2" 'BEGIN{exit !(a>b)}'; }
run() { # name, power, route, note, extra-am-args, checks...
  local name="$1" pw="$2" rt="$3" nt="$4" extra="$5"; shift 5
  adb shell am force-stop com.femi.tafel; adb shell rm -f /sdcard/Tafel/session.json
  adb shell am start -n $H >/dev/null; sleep 3
  [ -n "$extra" ] && { adb shell "am start $extra" >/dev/null; sleep 6; adb shell am start -n $H >/dev/null; sleep 1; }
  adb logcat -c
  adb shell "am start -n $H --es power '$pw' --es route '$rt' --es note '$nt'" >/dev/null
  sleep 9
  local mods main
  mods=$(adb logcat -d -s tafelstat:I | grep " mods ")
  main=$(adb logcat -d -s tafelstat:I | grep "cpu=")
  local master=$(echo "$main" | grep -oE " peak=[0-9.]+" | cut -d= -f2 | sort -g | tail -1) cpu=$(echo "$main" | grep -oE " cpu=[0-9.]+" | cut -d= -f2 | sort -g | tail -1)
  local ok=1 why=""
  for chk in "$@"; do
    case "$chk" in
      master\>0) gt "$master" 0.002 || { ok=0; why="$why master=$master"; } ;;
      master\<=1) gt "$master" 1.0 && { ok=0; why="$why master=$master"; } ;;
      *\>0) id=${chk%>0}; v=$(peak "$mods" $id); gt "$v" 0.002 || { ok=0; why="$why app$id=${v:-off}"; } ;;
      *=0) id=${chk%=0}; v=$(peak "$mods" $id); gt "$v" 0.002 && { ok=0; why="$why app$id=$v(should be silent)"; } ;;
    esac
  done
  if [ $ok = 1 ]; then pass=$((pass+1)); echo "PASS  $name   (master $master, cpu $cpu)"; else fail=$((fail+1)); echo "FAIL  $name  $why"; echo "      $(echo "$mods" | tail -1)"; fi
}
NOTAP="0:1:0;0:2:0;0:4:0;0:5:0;0:7:0;0:8:0;0:9:0;0:14:0"
run "partials -> grainfield (insert)"           "1,2"     "$NOTAP;1:2:1;1:15:0"                      "1:60,1:64" "" 1\>0 2\>0 master\>0
run "grainfield -> neurosonde (the user's one)" "1,2,9"   "$NOTAP;1:2:1;1:15:0;2:9:1;2:15:0"         "1:57,1:64" "" 2\>0 9\>0 master\>0
run "obliqsound -> openprocess (send)"         "10,7"    "$NOTAP;10:7:1"                            "10:60"     "" 10\>0 7\>0 master\>0
run "oneirophone -> neurosonde"               "4,9"     "$NOTAP;4:9:1;4:15:0"                      "4:69"      "" 4\>0 9\>0 master\>0
run "chain partials>grainfield>openproc>neuro" "1,2,7,9" "$NOTAP;1:2:1;1:15:0;2:7:1;2:15:0;7:9:1;7:15:0" "1:60,1:67" "" 2\>0 7\>0 9\>0 master\>0
run "feedback loop openproc<->grainfield"     "1,2,7"   "$NOTAP;1:7:1;7:2:1;2:7:0.9"               "1:60"      "" 7\>0 2\>0 master\>0 master\<=1
run "kt1 -> cassetter (one app: kit stays heard)" "13,8"    "$NOTAP;13:8:1;13:15:1"                    "13:36,13:38" "" 13\>0 master\>0
run "spreekbuis -> grainfield"                  "14,2"    "$NOTAP;14:2:1"                            "14:60"     "" 14\>0 2\>0 master\>0
run "tap radio -> grainfield clouds + paths"     "2,5"     "0:2:1"                                    ""          "-n com.femi.tafel/.TapActivity --es play http://ice1.somafm.com/groovesalad-128-mp3" 2\>0 5\>0 master\>0
run "tap radio -> grainfield + neurosonde"      "2,9"    "0:2:1;0:9:1"                              ""          "-n com.femi.tafel/.TapActivity --es play http://ice1.somafm.com/groovesalad-128-mp3" 2\>0 9\>0 master\>0
run "insert really removes the dry"             "1,7"     "$NOTAP;1:7:0;1:15:0"                      "1:60"      "" 7=0
adb shell am start -n $H --ez alloff true >/dev/null
echo "routing: $pass passed, $fail failed"
