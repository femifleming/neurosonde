#!/bin/bash
# build host/out/costprobe incrementally (each .cpp recompiled only when it or a header next to it changed);
# then: host/out/costprobe <id> [name=value ...]
set -e
cd "$(dirname "$0")/.."
mkdir -p host/out/obj
CXX="clang++ -std=c++17 -O2 -g -Wno-deprecated-declarations -Ijni/core"
objs=()
for f in host/costprobe.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp"); do
  o="host/out/obj/$(echo "$f" | tr '/' '_').o"
  dir=$(dirname "$f")
  newer=$(find "$f" "$dir" jni/core -maxdepth 1 -name "*.h" -newer "$o" 2>/dev/null | head -1)
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ -n "$newer" ]; then $CXX -c "$f" -o "$o" & fi
  objs+=("$o")
done
wait
$CXX "${objs[@]}" -o host/out/costprobe
