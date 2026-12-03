#!/bin/bash
# Neurosonde on a tablet: internet radio in, every engine (0..8) alone then with layer 2, the ear tracking, the master
# limiter clean/soft. One line per step: engine, cpu, peaks, crashes.  ANDROID serial as $1.
s="$1"; source "$(dirname "$0")/kt.sh"
H=com.femi.tafel/.HomeActivity
sp() { adb -s $s shell am start -n $H --es setparam "$1" >/dev/null; }
adb -s $s logcat -c
kstart $s TapActivity --es play "${2:-http://ice1.somafm.com/groovesalad-128-mp3}"; sleep 8
kstart $s apps.NeuroActivity --ei nspage 2; sleep 10
for e in 0 1 2 3 4 5 6 7 8; do
  sp 9:layerb:0; sp 9:enga:$e; sleep 7
  echo "engine $e: $(kstat $s 2 | tr '\n' ' ' | sed -E 's/.*cpu=([0-9.]+) cpupeak=([0-9.]+) peak=([0-9.]+) modpeak=([0-9.]+) modcpu=([0-9.]+).*underruns=([0-9]+) xruns=([0-9]+) quality=([0-9.]+).*cb=([0-9.]+)ms.*/cpu \1 peak-cpu \2 out \3 neuro \4 neuro-cpu \5 underruns \6 xruns \7 q \8 cb \9ms/')"
done
for e in 0 3 6 8; do sp 9:enga:$e; sp 9:engb:$(( (e+4) % 9 )); sp 9:layerb:1; sleep 7
  echo "layers $e+$(( (e+4) % 9 )): $(kstat $s 2 | tr '\n' ' ' | sed -E 's/.*cpu=([0-9.]+) cpupeak=([0-9.]+) peak=([0-9.]+) modpeak=([0-9.]+) modcpu=([0-9.]+).*underruns=([0-9]+) xruns=([0-9]+) quality=([0-9.]+).*/cpu \1 peak-cpu \2 out \3 neuro \4 neuro-cpu \5 underruns \6 xruns \7 q \8/')"; done
sp 9:layerb:0; sp 9:enga:0
for soft in 0 1; do sp 15:soft:$soft; sp 15:volume:6; sp 9:gain:24; sleep 6; echo "master soft=$soft hot: $(kstat $s 1 | sed -E 's/.*peak=([0-9.]+).*limit=([0-9.]+).*/out \1 limit \2 db/')"; done
sp 15:volume:0; sp 9:gain:0; sp 15:soft:0
echo "crashes:"; kcrash $s
