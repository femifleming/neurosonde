#!/bin/bash
# Install Tafel on every connected Fire HD 7 (USB), in parallel. Usage: dist/install-all.sh [apk] [--fresh]
#   --fresh: also forget the saved session (apps back to their defaults; sounds, memories and recordings stay)
cd "$(dirname "$0")/.."
export PATH=$PATH:$HOME/Library/Android/sdk/platform-tools
APK="build/tafel.apk"; FRESH=0
for a in "$@"; do case "$a" in --fresh) FRESH=1;; *) APK="$a";; esac; done
[ -f "$APK" ] || { echo "no $APK (run ./build.sh)"; exit 1; }
for s in $(adb devices | awk '$2=="device"{print $1}'); do
  ( r=$(adb -s "$s" install -r "$APK" 2>&1 | tail -1)
    [ $FRESH = 1 ] && { adb -s "$s" shell am force-stop com.femi.tafel; adb -s "$s" shell rm -f /sdcard/Tafel/session.json; }
    adb -s "$s" shell am start -n com.femi.tafel/.HomeActivity >/dev/null
    echo "$s: $r" ) &
done; wait
