#!/bin/bash
# Build "Tafel Conductor.app" next to this script (ad-hoc signed; asks for microphone access the first time it streams).
set -e
cd "$(dirname "$0")"
A="Tafel Conductor.app"
rm -rf "$A"; mkdir -p "$A/Contents/MacOS"
swiftc -O tafel-conductor.swift -o "$A/Contents/MacOS/tafel-conductor"
cat > "$A/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>Tafel Conductor</string>
<key>CFBundleIdentifier</key><string>com.femi.tafel.conductor</string>
<key>CFBundleExecutable</key><string>tafel-conductor</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>LSMinimumSystemVersion</key><string>12.0</string>
<key>NSHighResolutionCapable</key><true/>
<key>NSMicrophoneUsageDescription</key><string>Tafel Conductor streams the input you pick (umleitung, BlackHole…) to the tablets.</string>
<key>NSLocalNetworkUsageDescription</key><string>Tafel Conductor finds and controls the Tafel tablets on your WiFi.</string>
</dict></plist>
P
# sign with an Apple Development identity when there is one: macOS then remembers the Local Network and Microphone
# permissions across rebuilds (an ad-hoc signature is a new app to it every build, and it asks again)
ID=$(security find-identity -v -p codesigning 2>/dev/null | awk '/Apple Development/{print $2; exit}')   # by hash: two certs can share a name
if [ -n "$ID" ]; then codesign --force --options runtime --entitlements /dev/stdin -s "$ID" "$A" <<E >/dev/null 2>&1 || codesign --force -s "$ID" "$A"
<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>com.apple.security.device.audio-input</key><true/></dict></plist>
E
else codesign --force -s - "$A"; fi
echo "built $A"
