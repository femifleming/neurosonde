#!/bin/bash
# host builds: dsptest (core) and hosttest (all modules). Usage: host/build.sh && host/out/hosttest all
set -e
cd "$(dirname "$0")/.."
mkdir -p host/out
CXX="clang++ -std=c++17 -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-private-field"
$CXX host/dsptest.cpp -o host/out/dsptest
$CXX -Ijni/core host/hosttest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/hosttest
# rack routing checks (grainfield -> cassetter input recording, recorder never mutes the tap)
$CXX -Ijni/core host/rackrec.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/rackrec
# kt1 · cassetter as one instrument: kit -> cassetter recording (bar-exact), steps -> tapes, timing, cost
$CXX -Ijni/core host/kitcass.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/kitcass
# grainfield: clouds + paths on one sound (grainmerge), the microsound features of the clouds (micro, after Roads)
$CXX -Ijni/core host/grainmerge.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/grainmerge
$CXX -Ijni/core host/micro.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/micro
$CXX -Ijni/core host/spiketest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/spiketest
# first blocks after power-on / first note / first speech <= 2x the median: host/out/firstblocks <id> [speak cmd]
$CXX -Ijni/core host/firstblocks.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/firstblocks
$CXX -Ijni/core host/firstblock.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/firstblock
# first blocks after power-on / first note <= 2x median; the same performance as spiketest timed in thread CPU time
# (robust on a loaded machine); the engine's own floor. host/out/firstblock [id..], host/out/costbench <id> [norand] [p=v]
$CXX -Ijni/core host/costbench.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/costbench
# level per app: one note at quality 1 / 0.75 / 0.5 (Quell, Glue off) + every factory preset: host/out/leveltest [id..] [--presets]
$CXX -Ijni/core host/leveltest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/leveltest
$CXX -Ijni/core host/basebench.cpp jni/core/Engine.cpp jni/core/Registry.cpp -o host/out/basebench
# Neurosonde's radio + weather (need the network): host/out/neuroradiotest [kiwi url], host/out/wxtest, host/out/radiotest <url>
$CXX -Ijni/core -Ijni/mods host/neuroradiotest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/neuroradiotest
$CXX -Ijni/core -Ijni/mods host/wxtest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/wxtest
$CXX host/radiotest.cpp jni/mods/NsNet.cpp -o host/out/radiotest
# CPU work: costs that hold on a busy machine (instructions), and the faster code checked against the old
#   host/out/costprobe <id> [name=value]   median / first blocks / page faults     host/abtest.sh <id> <file.cpp>  A/B
$CXX -Ijni/core host/costprobe.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/costprobe
$CXX -Ijni/core host/ffttest.cpp -o host/out/ffttest          # FFT bit-identical to the old one
$CXX -Ijni/core -Ijni/mods host/convsplit.cpp -o host/out/convsplit   # neural reverb: linear, time-invariant
$CXX -Ijni/core -Ijni/mods host/convbench.cpp -o host/out/convbench
$CXX -Ijni/core -Ijni/mods host/harmtest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp" ! -name Neuro.cpp) -o host/out/harmtest
# loudness under load shedding: host/out/qlevel <id> [--secs=N] [name=value]  (q 1 / 0.75 / 0.5 within +-1.5 dB)
$CXX -Ijni/core host/qlevel.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/qlevel
# Spreekbuis low power: the same sentence at low power / full rate compared (loudness, octave bands), and where its
# instructions go per part of process() (SPREEK_PROF). SPREEK_ROOT=<dir with data/> host/out/spreeklow | spreekprof [--preset=f]
$CXX -Ijni/core host/spreeklow.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/spreeklow
$CXX -DSPREEK_PROF -Ijni/core host/spreekprof.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/spreekprof
echo built
