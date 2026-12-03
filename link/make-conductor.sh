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
codesign --force -s - "$A"
echo "built $A"
