#!/usr/bin/env bash
# tablet_sandbox_decode.sh: decodes the same short movies on the tablet in software, as an ordinary program and as a program in a sandbox (like the
# media process of Firefox). Good: "sandbox" uses hardware, the kernel counted 120 pictures, and the checksums of one codec are equal.
set -euo pipefail
cd "$(dirname "$0")/.."
work=${TMPDIR:-/tmp}/tablet-sandbox-decode; mkdir -p "$work"
source=(-f lavfi -i "testsrc2=size=1920x1080:rate=30:duration=5,noise=alls=12:allf=t" -pix_fmt yuv420p -g 60)
make() { [ -s "$work/$1.mp4" ] || ffmpeg -v error -y "${source[@]}" "${@:2}" "$work/$1.mp4" 2>/dev/null; }
make h264 -c:v libx264 -preset veryfast -b:v 6M & make hevc -c:v libx265 -preset ultrafast -b:v 5M -tag:v hvc1 -x265-params log-level=error &
make vp9 -c:v libvpx-vp9 -deadline realtime -cpu-used 8 -row-mt 1 -b:v 5M & make av1 -c:v libsvtav1 -preset 12 -b:v 5M & wait
tar -cf - -C "$work" h264.mp4 hevc.mp4 vp9.mp4 av1.mp4 -C "$PWD/scripts/tablet" sandbox_decode_check.m | scripts/tablet_ssh.sh 'mkdir -p /tmp/sdc && tar -C /tmp/sdc -xf -'
scripts/tablet_ssh.sh 'bash -s 2>/dev/null' <<'S'
cd /tmp/sdc; C=/Library/Developer/CommandLineTools
$C/usr/bin/clang -isysroot $C/SDKs/MacOSX.sdk -O2 -fobjc-arc -w sandbox_decode_check.m -framework AVFoundation -framework VideoToolbox -framework CoreMedia \
    -framework CoreVideo -framework Foundation -o check || exit 1
for f in h264 hevc vp9 av1; do for how in "open software" open sandbox; do
    ./check $f.mp4 $how 2>/dev/null & p=$!; (sleep 15; kill $p 2>/dev/null) & w=$!; wait $p; kill $w 2>/dev/null
done; done
S
