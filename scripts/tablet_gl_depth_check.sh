#!/usr/bin/env bash
# tablet_gl_depth_check.sh [BUNDLE]: does OpenGL tell neighbouring layers apart (scripts/tablet/gl_depth_check.c)? With BUNDLE, a driver on this
# computer, that one is tested on the tablet without installing it.
set -euo pipefail
cd "$(dirname "$0")/.."
tar -C scripts/tablet -cf - gl_depth_check.c gl_driver.m | scripts/tablet_ssh.sh 'rm -rf /tmp/glcheck; mkdir -p /tmp/glcheck && tar -C /tmp/glcheck -xf -'
[ -z "${1:-}" ] || tar -C "$(dirname "$1")" -czf - "$(basename "$1")" | scripts/tablet_ssh.sh 'tar -C /tmp/glcheck -xzf - && cat /Library/GPUBundles/NativeAdrenoMetal.publish > /tmp/glcheck/NativeAdrenoMetal.publish'   # the driver starts only next to this file
scripts/tablet_ssh.sh "cd /tmp/glcheck; C=/Library/Developer/CommandLineTools; build() { \$C/usr/bin/clang -isysroot \$C/SDKs/MacOSX.sdk -O1 -w \"\$@\"; }
build -DGL_SILENCE_DEPRECATION gl_depth_check.c -framework OpenGL -o check && build -dynamiclib -fobjc-arc gl_driver.m -framework Foundation -framework Metal -framework IOKit -o gl_driver.dylib || exit 2
${1:+HEAP_CHECK_DRIVER=/tmp/glcheck/$(basename "$1") DYLD_INSERT_LIBRARIES=/tmp/glcheck/gl_driver.dylib} ./check 2>/tmp/glcheck/err; r=\$?; grep -a '^driver' /tmp/glcheck/err; exit \$r"
