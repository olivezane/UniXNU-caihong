#!/usr/bin/env bash
# tablet_group_check.sh GROUPS "ENV..."...: compile scripts/tablet/group_check.m on the tablet and run it once per argument with those settings.
# It starts through `open`, in the desktop session, as programs of the user do.
set -euo pipefail
cd "$(dirname "$0")/.."
n=$1; shift
scripts/tablet_ssh.sh 'mkdir -p /tmp/gc/G.app/Contents/MacOS && cat > /tmp/gc/group_check.m' < scripts/tablet/group_check.m
{ cat <<'S'
cd /tmp/gc; C=/Library/Developer/CommandLineTools
$C/usr/bin/clang -isysroot $C/SDKs/MacOSX.sdk -O1 -w -fobjc-arc group_check.m -framework Cocoa -framework IOSurface -framework Metal -o G.app/Contents/MacOS/G || exit 1
echo '<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>G</string><key>CFBundleIdentifier</key><string>org.unixnu.groupcheck</string><key>LSUIElement</key><true/></dict></plist>' > G.app/Contents/Info.plist
run() { e="$1"; a=(); for v in $e; do a+=(--env "$v"); done; rm -f out err; touch out err
  open -n -W --stdout /tmp/gc/out --stderr /tmp/gc/err "${a[@]}" G.app --args "$N"; echo "$e => $(tail -8 out) $(grep -v -e NM- -e 'Unable to block' err | head -2 | cut -c1-200)"; }
S
  echo "N=$n"; for e in "$@"; do echo "run '$e'"; done; } | scripts/tablet_ssh.sh 'bash -s'
