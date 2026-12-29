#!/usr/bin/env bash
# tablet_restart_loop.sh IMAGE COUNT DIRECTORY: COUNT times restart the running macOS into fastboot (Fastboot.app) and start IMAGE from memory.
# Nothing on the tablet is flashed. Stops at the first restart or start that hangs and sends nothing more, so that the screen can be read;
# somebody then has to use the keys. Ask the owner before running this: open programs are closed.
cd "$(dirname "$0")/.." || exit 1
image=$1 count=$2 out=$3
[ -f "$image" ] && [ "$count" -gt 0 ] 2>/dev/null && [ -n "$out" ] || { sed -n 2p "$0" | cut -c3-; exit 2; }
mkdir -p "$out"; log=$out/restarts.txt
say() { echo "$(date '+%F %T') $*" | tee -a "$log"; }
ready() { local s; s=$(timeout 5 fastboot devices 2>/dev/null | cut -f1 | head -1); [ -n "$s" ] && grep -qF "\"fastboot_serial\": \"$s\"" device.json; }
tablet() { timeout "$1" scripts/tablet_ssh.sh "$2" 2>/dev/null; }
until_ready() { local end=$((SECONDS + $1)); until ready; do [ $SECONDS -lt $end ] || return 1; sleep 1; done; }
say "image $(sha256sum "$image" | cut -c1-16), $count restarts, ${RESTART_LOOP_USE:-60} s in macOS before each"
for i in $(seq "$count"); do
    tablet 20 'sysctl -n kern.boottime vm.loadavg hw.opd2404_shell_status; pmset -g batt | tail -1' > "$out/before-$i.txt" ||
        { say "restart $i: no answer before the restart"; exit 1; }
    tablet 20 'open /Applications/Fastboot.app' || { say "restart $i: Fastboot.app did not open"; exit 1; }
    begin=$SECONDS
    until_ready "${RESTART_LOOP_LIMIT:-120}" || {
        lsusb > "$out/hang-usb.txt"
        answer=no; tablet 15 true && answer=yes
        say "restart $i: HUNG, not in fastboot after $((SECONDS - begin)) s; SSH answers: $answer; USB: $(grep -iE '05c6|18d1|22d9' "$out/hang-usb.txt" || echo nothing)"
        exit 1; }
    took=$((SECONDS - begin))
    timeout 60 fastboot boot "$image" > "$out/fastboot-$i.txt" 2>&1 || { say "restart $i: fastboot refused the image"; exit 1; }
    begin=$SECONDS; sleep 15
    until tablet 12 'uptime' > "$out/after-$i.txt"; do
        [ $((SECONDS - begin)) -lt 180 ] || { say "restart $i: in fastboot after $took s, then the START HUNG (no SSH after 180 s)"; exit 1; }
        sleep 2
    done
    say "restart $i: in fastboot after $took s, macOS answers after $((SECONDS - begin)) s"
    [ "$i" = "$count" ] || sleep "${RESTART_LOOP_USE:-60}"
done
say "$count restarts, none hung"
