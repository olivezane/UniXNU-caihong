#!/usr/bin/env bash
# tablet_button_probe.sh OUT_DIR [ROUNDS] [mouse]: compile scripts/tablet/button_probe.m on the tablet (needs its Command Line Tools), run it there as an
# application and fetch the recording. scripts/show_button_probe.py turns it into pictures.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p "$1"
# PROBE_NAME: name of the program. The Metal driver treats a program called WindowServer differently.
A=/tmp/ButtonProbe.app/Contents N=${PROBE_NAME:-probe}
scripts/tablet_ssh.sh "rm -rf /tmp/ButtonProbe.app; mkdir -p $A/MacOS; cat > /tmp/button_probe.m" < scripts/tablet/button_probe.m
scripts/tablet_ssh.sh "cat > $A/Info.plist" <<X
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>CFBundleIdentifier</key><string>org.unixnu.button-probe</string>
<key>CFBundleExecutable</key><string>$N</string><key>CFBundlePackageType</key><string>APPL</string><key>NSHighResolutionCapable</key><true/></dict></plist>
X
C=/Library/Developer/CommandLineTools
scripts/tablet_ssh.sh "$C/usr/bin/clang -isysroot \$(ls -d $C/SDKs/MacOSX.sdk) -O1 -fobjc-arc -Wno-deprecated-declarations /tmp/button_probe.m -framework Cocoa -framework QuartzCore -framework Metal -o $A/MacOS/$N || exit 1
  codesign -s - -f /tmp/ButtonProbe.app 2>/dev/null; : > /tmp/button_probe.log; open -n -W ${PROBE_ENV:-} /tmp/ButtonProbe.app --args /tmp/button_probe.bin ${2:-2} ${3:-}; cat /tmp/button_probe.log"
scripts/tablet_ssh.sh 'gzip -1 -c /tmp/button_probe.bin' | gunzip > "$1/probe.bin"
ls -l "$1/probe.bin"
