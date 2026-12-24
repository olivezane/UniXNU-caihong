#!/usr/bin/env bash
# tablet_web_probe.sh OUT_DIR NAME URL [SECONDS] [JS_FILE]: open a page on the tablet in a window of its own (scripts/tablet/web_probe.m, without
# cookies or sign-in) and fetch the pictures and the result of the script into OUT_DIR.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$1 name=$2 url=$3 sec=${4:-15} js=${5:-scripts/tablet/web_probe_bilibili.js}; mkdir -p "$out"
tar -C scripts/tablet -cf - web_probe.m web_layers.html | scripts/tablet_ssh.sh 'mkdir -p /tmp/webp/P.app/Contents/MacOS && tar -C /tmp/webp -xf -'
scripts/tablet_ssh.sh 'cat > /tmp/webp/s.js' < "$js"
scripts/tablet_ssh.sh 'bash -s' <<S
set -e; cd /tmp/webp; rm -f r.json r-*.png; C=/Library/Developer/CommandLineTools
if ! cmp -s web_probe.m built.m; then \$C/usr/bin/clang -isysroot \$C/SDKs/MacOSX.sdk -O1 -fobjc-arc -w web_probe.m -framework Cocoa -framework WebKit -o P.app/Contents/MacOS/P; cp web_probe.m built.m; fi
cat > P.app/Contents/Info.plist <<X
<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>P</string><key>CFBundleIdentifier</key><string>org.unixnu.webprobe</string><key>NSHighResolutionCapable</key><true/></dict></plist>
X
open -n -W ${PROBE_ENV:-} P.app --args '$url' /tmp/webp/r $sec /tmp/webp/s.js; ls -la r*
S
scripts/tablet_ssh.sh 'tar -C /tmp/webp -czf - $(cd /tmp/webp && ls r.json r-*.png)' | tar -C "$out" -xzf - --transform "s/^r/$name/"
