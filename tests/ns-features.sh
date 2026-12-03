#!/bin/bash
# Neurosonde features on one tablet ($1 = serial), driven through test hooks; prints ok/FAIL per feature.
# Needs internet (a radio stream feeds it). Uses: tests/kt.sh, TestHooks setparam/cmd/getstate.
s="$1"; source "$(dirname "$0")/kt.sh"
H=com.femi.tafel/.HomeActivity
sp() { adb -s $s shell am start -n $H --es setparam "$1" >/dev/null; }
cmd() { adb -s $s shell am start -n $H --es cmd "'$1'" >/dev/null; }
gs() { local r="" k; for k in 1 2 3; do adb -s $s logcat -c; adb -s $s shell am start -n $H --es getstate "9:$1" >/dev/null; sleep 2
  r=$(adb -s $s logcat -d -s tafeltest:I | grep getstate | tail -1 | tr -d '\r' | sed 's/.*getstate 9 //'); [ -n "$r" ] && break; done; echo "$r"; }
val() { echo "$1" | tr ' ' '\n' | grep "^$2=" | cut -d= -f2; }
check() { if [ "${2:-}" = 1 ]; then echo "ok    $1  $3"; else echo "FAIL  $1  $3"; FAILS=$((FAILS+1)); fi; }
gt() { awk -v a="$1" -v b="$2" 'BEGIN{exit !(a>b)}'; }
FAILS=0
kstart $s TapActivity --es play "${2:-http://ice1.somafm.com/groovesalad-128-mp3}"; sleep 8
kstart $s apps.NeuroActivity --ei nspage 0; sleep 15
v=$(gs 5,6,16); check "learns from the internet stream" "$(gt "$(val "$v" 5)" 200 && echo 1)" "$v"
# memories
cmd 9:4:2; sleep 2; v=$(gs 30); check "memory 3 kept" "$([ "$(val "$v" 30)" = "13.0" ] && echo 1)" "$v"
cmd 9:5:2; sleep 2; v=$(gs 30); check "memory 3 recalled" "$([ "$(val "$v" 30)" = "-13.0" ] && echo 1)" "$v"
# snapshots
sp 9:transpose:0; cmd 9:10:0; sp 9:transpose:7; cmd 9:10:1; sleep 1; v=$(gs 40,41,50); check "two snapshots kept" "$([ "$(val "$v" 40)" = "1.0" ] && [ "$(val "$v" 41)" = "1.0" ] && echo 1)" "$v"
sp 9:sglide:0; cmd 9:11:0; sleep 2; adb -s $s logcat -c; adb -s $s shell am start -n $H --es getparam 9:transpose >/dev/null; sleep 1
t=$(adb -s $s logcat -d -s tafeltest:I | grep getparam | tail -1 | tr -d '\r' | sed 's/.*= \([-0-9.]*\).*/\1/'); check "recall snapshot 1 (transpose back to 0)" "$([ "$t" = "0.0" ] && echo 1)" "transpose=$t"
sp 9:scenea:0; sp 9:sceneb:1; sp 9:smorphon:1; sp 9:smorph:0.5; sleep 2; adb -s $s logcat -c; adb -s $s shell am start -n $H --es getparam 9:transpose >/dev/null; sleep 1
t=$(adb -s $s logcat -d -s tafeltest:I | grep getparam | tail -1 | tr -d '\r' | sed 's/.*= \([-0-9.]*\).*/\1/'); check "morph a<->b halfway (transpose ~3.5)" "$(awk -v t="$t" 'BEGIN{exit !(t>3 && t<4)}' && echo 1)" "transpose=$t"
sp 9:smorphon:0; sp 9:tlbeats:0; sp 9:timeline:1; s1=$(val "$(gs 51)" 51); sleep 4; s2=$(val "$(gs 51)" 51); sleep 3; s3=$(val "$(gs 51)" 51)
check "timeline steps through snapshots" "$([ "$s1$s2$s3" != "$s1$s1$s1" ] && echo 1)" "$s1 $s2 $s3"
sp 9:timeline:0; cmd 9:12:1; sleep 1; v=$(gs 41); check "clear snapshot 2" "$([ "$(val "$v" 41)" = "0.0" ] && echo 1)" "$v"
# route + dream + wander move the probe
cmd "9:2:0.1:0.1;9:2:0.9:0.9;9:2:0.1:0.9"; sp 9:route:1; sp 9:routespd:0.5; a=$(gs 0,1); sleep 3; b=$(gs 0,1); check "fly route moves the probe" "$([ "$a" != "$b" ] && echo 1)" "$a -> $b"
sp 9:route:0; cmd 9:3; sp 9:dream:1; a=$(gs 0,1,19); sleep 4; b=$(gs 0,1,19); check "dream walks" "$([ "$a" != "$b" ] && echo 1)" "$a -> $b"
sp 9:dream:0
# words
kstart $s apps.NeuroActivity --ei nspage 5; sleep 3; ktap $s 1000 220; sleep 1; adb -s $s shell input text "cold%sglass%scathedral%sat%snight%sslowly%swaking"; adb -s $s shell input keyevent 4; sleep 4
v=$(gs 95,99); check "patch notes read through the lexicon" "$(gt "$(val "$v" 95)" 4 && echo 1)" "$v"
sp 9:read:1; sleep 4; v=$(gs 96,97); check "read along moves" "$(gt "$(val "$v" 97)" 0 && echo 1)" "$v"
# neural reverb freeze, ear tones, engines under words
sp 9:nconv:0.6; sp 9:ncfreeze:1; sleep 3; sp 9:ncfreeze:0; sp 9:enga:8; sp 9:ettrack:2; sleep 5
v=$(gs 210,211,212,213); check "ear tones follow the input (+ harmonies)" "$(gt "$(val "$v" 213)" 30 && echo 1)" "$v"
sp 9:enga:0; sp 9:nconv:0.25
# forget
cmd 9:1; sleep 3; v=$(gs 5); check "forget starts the map over" "$(awk -v f="$(val "$v" 5)" 'BEGIN{exit !(f<400)}' && echo 1)" "$v"
st=$(kstat $s 2 | tr '\n' ' ')
pk=$(echo "$st" | sed -E 's/.* peak=([0-9.]+).*/\1/'); check "master peak under the ceiling" "$(awk -v p="$pk" 'BEGIN{exit !(p<=0.892)}' && echo 1)" "peak=$pk"
c=$(kcrash $s); check "no crash" "$([ -z "$c" ] && echo 1)" "$c"
echo "features: $FAILS failed"
