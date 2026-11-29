#!/bin/bash
# Is jni/mods/ns_radio, ns_weather what tools/sync_ns_radio.sh would make from ~/neural-instrument now? (no writes)
SRC="${NS_SRC:-$HOME/neural-instrument/Source}"
cd "$(dirname "$0")/.."
n=0; bad=0
for d in radio weather; do
  for f in "$SRC"/$d/*; do
    b=$(basename "$f"); n=$((n+1))
    sed -e 's#<juce_core/juce_core.h>#"../ns_juce/juce_shim.h"#' \
        -e 's#<juce_audio_basics/juce_audio_basics.h>#"../ns_juce/juce_shim.h"#' \
        -e 's#<juce_audio_formats/juce_audio_formats.h>#"../ns_juce/juce_shim.h"#' \
        -e 's#"../../third_party/minimp3/minimp3.h"#"../ns_third/minimp3.h"#' \
        -e 's#std::thread\([^_a-zA-Z:]\)#ns::BgThread\1#g' "$f" | cmp -s - "jni/mods/ns_$d/$b" || { echo "differs: $d/$b"; bad=$((bad+1)); }
  done
done
echo "$n files checked, $bad differ"
