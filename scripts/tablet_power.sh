#!/usr/bin/env bash
# tablet_power.sh [SECONDS]: run scripts/tablet/power.sh on the tablet.
cd "$(dirname "$0")/.." && exec scripts/tablet_ssh.sh "bash -s ${1:-50} ${2:-}" < scripts/tablet/power.sh
