#!/usr/bin/env bash
# tablet_camera_mic.sh FOLDER: run scripts/tablet/camera_mic_check.m as an app on the tablet and fetch its report and pictures. The owner allows the camera and the
# microphone on the screen, the first time. The pictures are deleted on the tablet afterwards.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p "$1"
scripts/tablet_ssh.sh 'rm -rf /tmp/pad-check; mkdir -m 700 /tmp/pad-check; cat > /tmp/pad-check/check.m' < scripts/tablet/camera_mic_check.m
scripts/tablet_ssh.sh 'bash -s' <<'EOF'
set -e
C=/Library/Developer/CommandLineTools; A=$HOME/Applications/PadCheck.app; mkdir -p $A/Contents/MacOS
if ! cmp -s /tmp/pad-check/check.m $A/Contents/check.m; then
  cat > $A/Contents/Info.plist <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>CFBundleIdentifier</key><string>org.unixnu.pad-check</string><key>CFBundleName</key><string>PadCheck</string>
<key>CFBundleExecutable</key><string>PadCheck</string><key>CFBundlePackageType</key><string>APPL</string><key>CFBundleShortVersionString</key><string>1</string>
<key>NSCameraUsageDescription</key><string>检查前后摄像头：各拍一张照片。</string>
<key>NSMicrophoneUsageDescription</key><string>检查麦克风：只统计断音，不保存录音。</string></dict></plist>
P
  $C/usr/bin/clang -isysroot $C/SDKs/MacOSX.sdk -O1 -fobjc-arc /tmp/pad-check/check.m -framework AppKit -framework AVFoundation -framework CoreMedia \
    -framework CoreVideo -framework CoreImage -framework CoreGraphics -o $A/Contents/MacOS/PadCheck
  codesign -f -s - $A
  cp /tmp/pad-check/check.m $A/Contents/check.m
fi
open $A
EOF
for i in $(seq 1 90); do scripts/tablet_ssh.sh 'grep -q ^done /tmp/pad-check/result.txt 2>/dev/null' && break; sleep 3; done
scripts/tablet_ssh.sh 'cd /tmp/pad-check && tar cf - result.txt $(ls | grep jpg)' | tar xf - -C "$1"
scripts/tablet_ssh.sh 'rm -rf /tmp/pad-check'
cat "$1/result.txt"
