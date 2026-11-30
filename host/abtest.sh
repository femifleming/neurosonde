#!/bin/bash
# A/B one module source: render app <id> with master's version of <file.cpp> and with the working copy (everything
# else the working copy), then compare the two outputs byte for byte.
#   host/abtest.sh <id> <jni/mods/X.cpp> [seconds] [name=value ...]
set -e
cd "$(dirname "$0")/.."
id=$1; file=$2; secs=${3:-10}; shift 3 || true
bash host/costprobe.sh            # keeps host/out/obj current
CXX="clang++ -std=c++17 -O2 -g -Wno-deprecated-declarations -Ijni/core"
mkdir -p host/out/ab
$CXX -c host/render.cpp -o host/out/ab/render.o
cur=host/out/obj/$(echo "$file" | tr '/' '_').o
objs=$(ls host/out/obj/*.o | grep -v costprobe.cpp.o)
git show "master:$file" > "host/out/ab/$(basename "$file")"
$CXX -I"$(dirname "$file")" -c "host/out/ab/$(basename "$file")" -o host/out/ab/old.o
$CXX $objs host/out/ab/render.o -o host/out/ab/render_new
$CXX $(echo "$objs" | grep -v "^$cur$") host/out/ab/old.o host/out/ab/render.o -o host/out/ab/render_old
host/out/ab/render_old "$id" host/out/ab/old.raw "$secs" "$@"
host/out/ab/render_new "$id" host/out/ab/new.raw "$secs" "$@"
if cmp -s host/out/ab/old.raw host/out/ab/new.raw; then echo "identical ($(wc -c < host/out/ab/new.raw | tr -d ' ') bytes)"; else echo "DIFFERENT"; cmp host/out/ab/old.raw host/out/ab/new.raw | head -1; fi
