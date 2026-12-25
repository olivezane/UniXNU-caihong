#!/usr/bin/env bash
# tablet_sandbox_steps.sh DIRECTORY [IDLE_SECONDS]: looks for the step at which an image with the video plug-in stops the tablet. Streams the tablet's
# messages to DIRECTORY from the first moment it answers, does nothing for IDLE_SECONDS (default 25: only what starts by itself), then one step at a
# time. steps.txt names the last step begun; kernel.log and user.log hold what came before the end.
set -uo pipefail
cd "$(dirname "$0")/.."; out=$1; idle=${2:-25}; mkdir -p "$out"; steps=$out/steps.txt; : > "$steps"
work=${TMPDIR:-/tmp}/tablet-sandbox-decode
say() { echo "$(date +%T) $*" | tee -a "$steps"; }
on() { timeout "$1" scripts/tablet_ssh.sh "$2" 2>&1 | grep -v NM-V2 | tee -a "$steps"; [ "${PIPESTATUS[0]}" = 0 ] || { say "STOPPED in this step"; exit 1; }; }
timeout 90 scripts/tablet_ssh.sh --wait 80 'uptime' | tee -a "$steps"; [ "${PIPESTATUS[0]}" = 0 ] || { say "no answer"; exit 1; }
timeout 400 scripts/tablet_ssh.sh '/usr/bin/log stream --style compact --predicate "processID == 0 AND NOT (eventMessage BEGINSWITH \"Sandbox\")"' > "$out/kernel.log" 2>&1 & a=$!
timeout 400 scripts/tablet_ssh.sh '/usr/bin/log stream --info --style compact --predicate "process == \"VTDecoderXPCService\" OR process == \"plugin-container\" OR process == \"check\" OR sender == \"VideoToolbox\""' > "$out/user.log" 2>&1 & b=$!
timeout 400 scripts/tablet_ssh.sh 'while :; do echo "$(date +%T) $(sysctl -n hw.opd2404_iris33_status | grep -oE "irqs=[0-9]+|susp=[0-9]+|res=[0-9]+|sessions=[0-9]+| out=[0-9]+|pages=[0-9]+" | tr "\n" " ")"; sleep 0.5; done' > "$out/decoder.log" 2>&1 & c=$!
trap 'kill $a $b $c 2>/dev/null' EXIT
say "step 0: nothing, $idle s"; for ((i = 0; i < idle; i += 5)); do on 10 'uptime >/dev/null'; sleep 4; done
say "step 1: the plug-in directory"; on 10 'mount | grep Plug-Ins; ls /System/Library/Video/Plug-Ins | grep -c .'; sleep 3
say "step 2: 20 MB over the network"; tar -cf - -C "$work" h264.mp4 hevc.mp4 vp9.mp4 av1.mp4 -C "$PWD/scripts/tablet" sandbox_decode_check.m | timeout 40 scripts/tablet_ssh.sh 'mkdir -p /tmp/sdc && tar -C /tmp/sdc -xf -' || { say "STOPPED in this step"; exit 1; }; sleep 3
say "step 3: compile"; on 40 'cd /tmp/sdc; C=/Library/Developer/CommandLineTools; $C/usr/bin/clang -isysroot $C/SDKs/MacOSX.sdk -O2 -fobjc-arc -w sandbox_decode_check.m -framework AVFoundation -framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework Foundation -o check; echo $?'; sleep 3
for f in h264 hevc vp9 av1; do say "step 4: $f in a sandbox"; on 25 "cd /tmp/sdc; ./check $f.mp4 sandbox; true"; sleep 1; done
say "all steps done"; on 10 uptime
