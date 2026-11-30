#!/bin/bash
# min-of-3 costbench median (the Mac is shared and loaded): host/cost3.sh <binary> <id> [args...]
B="$1"; shift
best=999999; worst=0
for k in 1 2 3; do
  line=$("$B" "$@")
  med=$(echo "$line" | sed -n 's/.*median *\([0-9]*\) us.*/\1/p')
  w=$(echo "$line" | sed -n 's/.*worst *\([0-9]*\).*/\1/p')
  [ -n "$med" ] && [ "$med" -lt "$best" ] && best=$med && worst=$w
done
echo "$* : median $best us (worst $worst)"
