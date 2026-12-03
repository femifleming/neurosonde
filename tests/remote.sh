#!/bin/bash
# Remote control over WiFi (UDP 47802): every tablet the beacon finds answers ping/status/params, a set comes back,
# a repeated #id is answered but not run twice. Needs the Mac and the tablets on the same network.
S="$(dirname "$0")/../link/tafel-say"
$S find || exit 1
$S all ping
id=$RANDOM; $S all "#$id set neuro transpose 2" ; $S all "#$id set neuro transpose 5"   # 2nd: same id -> old answer, value stays 2
$S all get neuro transpose
$S all "set neuro transpose 0"
$S all params 9 | grep -c "^p " | sed 's/^/params lines: /'
$S all status
