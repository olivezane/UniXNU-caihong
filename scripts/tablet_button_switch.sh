#!/usr/bin/env bash
# tablet_button_switch.sh OUT_DIR ROUNDS NAME=VALUE...: run the button test once per switch (hw.opd2404_NAME), each time put back afterwards.
# Needs an image built with UNIXNU_PAD_SCREEN_DIAG=1.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$1 rounds=$2; shift 2
for s in "$@"; do
  name=hw.opd2404_${s%%=*} value=${s#*=}
  old=$(scripts/tablet_ssh.sh "sysctl -n $name")
  scripts/tablet_ssh.sh "sysctl $name=$value" | tail -1
  scripts/tablet_button_probe.sh "$out/$s" "$rounds" > "$out/$s.log" 2>&1 || mkdir -p "$out/$s"
  scripts/tablet_ssh.sh "sysctl $name=$old" > /dev/null
  python3 scripts/check_button_probe.py "$out/$s/probe.bin"
done
