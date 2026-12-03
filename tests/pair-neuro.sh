#!/bin/bash
# One instrument feeding Neurosonde (the user's main use): $1 serial, $2 app id (3 tantri, 1 partials, 10 obliqsound,
# 14 spreekbuis, 4 oneirophone), [$3 seconds]. The instrument goes ONLY into Neurosonde (not to the master), a note is
# held / the instrument plays, and we read: total cpu, peak cpu, Neurosonde's cpu and level, whether it learns,
# dropouts, and crashes.
s="$1"; id="$2"; secs="${3:-30}"; source "$(dirname "$0")/kt.sh"
H=com.femi.tafel/.HomeActivity
adb -s $s shell am start -n $H --ez alloff true >/dev/null; sleep 1
adb -s $s shell am start -n $H --es power "$id,9" >/dev/null
adb -s $s shell am start -n $H --es route "'0:9:0;$id:9:1;$id:15:0;9:15:1'" >/dev/null
adb -s $s logcat -c
notes() { case $id in
  3|14) adb -s $s shell am start -n $H --es note "$id:$1" >/dev/null ;;            # plucked / spoken: one at a time
  *)    adb -s $s shell am start -n $H --es note "$id:57,$id:64,$id:69" >/dev/null ;;
esac; }
kstart $s apps.NeuroActivity --ei nspage 1
adb -s $s logcat -c
f0=$(adb -s $s shell am start -n $H --es getstate 9:5 >/dev/null; sleep 2; adb -s $s logcat -d -s tafeltest:I | grep getstate | tail -1 | sed 's/.*5=//')
# play: a new note every 2 s (plucked strings and words die away; held synths are re-struck)
ps=(60 62 64 67 69 72 67 64); for ((k=0; k<secs/2; k++)); do notes ${ps[$((k%8))]}; sleep 2; done; adb -s $s shell am start -n $H --es getstate 9:5,6 >/dev/null; sleep 2
f1=$(adb -s $s logcat -d -s tafeltest:I | grep getstate | tail -1 | sed 's/.*getstate 9 //')
sleep 3
st=$(kstat $s 2 | tr '\n' ' ')
# peaks over the whole run (the per-app meters decay fast: a plucked or spoken app reads near zero a second later)
mx=$(adb -s $s logcat -d -s tafelstat:I | grep -o "mods [0-9:. ]*" | tr ' ' '\n' | grep ":" | awk -F: '{if($2>m[$1])m[$1]=$2} END{for(k in m) printf "%s:%.3f ", k, m[k]}')
cpumax=$(adb -s $s logcat -d -s tafelstat:I | grep -o "cpupeak=[0-9.]*" | cut -d= -f2 | sort -n | tail -1)
echo "app $id -> neurosonde: $(echo "$st" | sed -E 's/.*cpu=([0-9.]+) cpupeak=([0-9.]+) peak=([0-9.]+).*underruns=([0-9]+) xruns=([0-9]+) quality=([0-9.]+).*mods (.*) routes.*peakms (.*)/cpu \1 peak \2 out \3 underruns \4 xruns \5 quality \6 | mods \7 | ms \8/')  learned: $f0 -> $f1 | max peaks $mx | worst cpu $cpumax"
c=$(kcrash $s); [ -n "$c" ] && echo "CRASH: $c"
adb -s $s shell am start -n $H --ez alloff true >/dev/null
adb -s $s shell am start -n $H --es route "'0:9:1;$id:15:1;$id:9:0'" >/dev/null
