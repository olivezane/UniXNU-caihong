#!/usr/bin/env bash
# tablet_button_offscreen.sh OUT_DIR "ENV..."...: after scripts/tablet_button_probe.sh has built the program on the tablet, draw the enlarged
# buttons once per argument, with the settings of that argument (PROBE_*, NM_*), and say how many frames lost a button.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p "$1"; out=$1; shift
n=0
for e in "$@"; do
  n=$((n + 1)); args=; for v in PROBE_OFFSCREEN=${FRAMES:-120} $e; do args+=" --env $v"; done
  scripts/tablet_ssh.sh ": > /tmp/button_probe.log; open -n -W $args /tmp/ButtonProbe.app --args /tmp/button_probe.bin 1; grep -E 'frames, garbled|no layers|rror' /tmp/button_probe.log | grep -v submit | head -4 | cut -c1-200" | sed "s/^/[$n] $e: /"
  scripts/tablet_ssh.sh 'gzip -1 -c /tmp/button_probe.bin' | gunzip > "$out/$n.bin"
done
