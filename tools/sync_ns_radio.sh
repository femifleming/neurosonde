#!/bin/bash
# Re-sync Neurosonde's radio + weather sources from ~/neural-instrument into jni/mods/ns_radio, ns_weather.
# The files are copied unchanged except their JUCE / third-party include lines, which point at the tablet's
# stand-in (jni/mods/ns_juce/juce_shim.h) and the vendored minimp3, and every std::thread becomes ns::BgThread
# (it calls tf::threadBackground() first: Tafel keeps network / decoder threads below the audio). Run from the repo root.
set -e
SRC="${NS_SRC:-$HOME/neural-instrument/Source}"
cd "$(dirname "$0")/.."
mkdir -p jni/mods/ns_radio jni/mods/ns_weather jni/mods/ns_third
cp "$SRC"/radio/*.h jni/mods/ns_radio/
cp "$SRC"/weather/*.h "$SRC"/weather/*.cpp jni/mods/ns_weather/
cp "$SRC"/../third_party/minimp3/minimp3.h jni/mods/ns_third/ 2>/dev/null || true
for f in jni/mods/ns_radio/*.h jni/mods/ns_weather/*.h jni/mods/ns_weather/*.cpp; do
  sed -i '' \
    -e 's#<juce_core/juce_core.h>#"../ns_juce/juce_shim.h"#' \
    -e 's#<juce_audio_basics/juce_audio_basics.h>#"../ns_juce/juce_shim.h"#' \
    -e 's#<juce_audio_formats/juce_audio_formats.h>#"../ns_juce/juce_shim.h"#' \
    -e 's#"../../third_party/minimp3/minimp3.h"#"../ns_third/minimp3.h"#' \
    -e 's#std::thread\([^_a-zA-Z:]\)#ns::BgThread\1#g' \
    "$f"
done
echo "synced from $SRC: $(ls jni/mods/ns_radio | wc -l | tr -d ' ') radio + $(ls jni/mods/ns_weather | wc -l | tr -d ' ') weather files"
