#!/usr/bin/env bash
# tablet_hdr_check.sh [BUNDLE]: are HDR movies drawn in the right colours (scripts/tablet/hdr_layer_check.m)? They were black. With BUNDLE, a driver on
# this computer, that one is tested on the tablet without installing it. Opens no window.
set -euo pipefail
cd "$(dirname "$0")/.."
tar -C scripts/tablet -cf - hdr_layer_check.m | scripts/tablet_ssh.sh 'rm -rf /tmp/hdrcheck; mkdir -p /tmp/hdrcheck && tar -C /tmp/hdrcheck -xf -'
[ -z "${1:-}" ] || tar -C "$(dirname "$1")" -czf - "$(basename "$1")" | scripts/tablet_ssh.sh 'tar -C /tmp/hdrcheck -xzf - && cat /Library/GPUBundles/NativeAdrenoMetal.publish > /tmp/hdrcheck/NativeAdrenoMetal.publish'   # the driver starts only next to this file
scripts/tablet_ssh.sh "cd /tmp/hdrcheck; C=/Library/Developer/CommandLineTools; \$C/usr/bin/clang -isysroot \$C/SDKs/MacOSX.sdk -O1 -fobjc-arc -w hdr_layer_check.m -framework Cocoa \
-framework AVFoundation -framework CoreMedia -framework CoreVideo -framework QuartzCore -framework IOSurface -framework Metal -framework IOKit -o check || exit 2
${1:+HEAP_CHECK_DRIVER=/tmp/hdrcheck/$(basename "$1")} ./check 2>err; r=\$?; grep -aE ' nil |rc=-' err | cut -c1-200 | sort | uniq -c | head -3; rm -rf /tmp/hdrcheck; exit \$r"
