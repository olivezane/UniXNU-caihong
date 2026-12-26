#!/usr/bin/env bash
# tablet_logs.sh [SECONDS TO WAIT]: copies the tablet's records into out/logs/DATE-tablet/ over SSH and says which values look wrong.
# Changes nothing on the tablet. The files name the networks around it: out/ is not tracked, keep it that way.
cd "$(dirname "$0")/.." || exit 1
to=out/logs/$(date +%Y%m%d-%H%M%S)-tablet; mkdir -p "$to"
scripts/tablet_ssh.sh --wait "${1:-60}" 'cd /private/var/log && tar -cf - $(ls -d unixnu-* 2>/dev/null) 2>/dev/null' > "$to/logs.tar"
[ -s "$to/logs.tar" ] || { echo "nothing received" >&2; exit 1; }
tar --no-same-owner -xf "$to/logs.tar" -C "$to"
echo "$to"
python3 -I scripts/read_hardware_log.py "$to"/unixnu-hardware/start-*.log
