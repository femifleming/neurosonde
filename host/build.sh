#!/bin/bash
# host builds: dsptest (core) and hosttest (all modules). Usage: host/build.sh && host/out/hosttest all
set -e
cd "$(dirname "$0")/.."
mkdir -p host/out
CXX="clang++ -std=c++17 -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-private-field"
$CXX host/dsptest.cpp -o host/out/dsptest
$CXX -Ijni/core host/hosttest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/hosttest
echo built
