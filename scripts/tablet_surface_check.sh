#!/usr/bin/env bash
# tablet_surface_check.sh [BUNDLE_ON_TABLET]: does a program that reads a picture right after drawing it get all of it? See scripts/tablet/surface_read_check.m.
set -euo pipefail
cd "$(dirname "$0")/.."
scripts/tablet_ssh.sh 'cat > /tmp/surface_read_check.m' < scripts/tablet/surface_read_check.m
scripts/tablet_ssh.sh "C=/Library/Developer/CommandLineTools; \$C/usr/bin/clang -isysroot \$C/SDKs/MacOSX.sdk -O1 -fobjc-arc /tmp/surface_read_check.m -framework Foundation -framework Metal -framework IOKit -framework IOSurface -o /tmp/surface_read_check && ${1:+HEAP_CHECK_DRIVER=$1} /tmp/surface_read_check 4 2>/tmp/src.err; r=\$?; grep -v NM- /tmp/src.err | head -5; exit \$r"
