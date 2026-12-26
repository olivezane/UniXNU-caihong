#!/usr/bin/env bash
# tablet_rotate_check.sh [SECONDS]: can macOS turn the built-in display? See scripts/tablet/rotate_check.m. Somebody has to sit at the tablet:
# each position shows a red corner at the top left to touch. The picture goes back to normal by itself after about a minute at most.
set -euo pipefail
cd "$(dirname "$0")/.."
seconds=${1:-8}
[[ $seconds =~ ^[0-9]+$ ]] || { echo "usage: $0 [SECONDS]" >&2; exit 2; }
mkdir -p out/logs
scripts/tablet_ssh.sh 'cat > /tmp/rotate_check.m' < scripts/tablet/rotate_check.m
scripts/tablet_ssh.sh "C=/Library/Developer/CommandLineTools; \$C/usr/bin/clang -isysroot \$C/SDKs/MacOSX.sdk -O1 -fobjc-arc /tmp/rotate_check.m -framework Cocoa -o /tmp/rotate_check && /tmp/rotate_check $seconds" |
    tee "out/logs/$(date +%Y%m%d-%H%M)-rotate.txt"
