#!/bin/bash
# bash tests/hardware_log.sh: runs package/hardware-log/hardware-log.sh against a made-up system. Nothing here touches a real one.
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d) || exit 1; trap 'rm -rf "${T:?}"' EXIT; export T
mkdir -p "$T/bin" "$T/log" "$T/small" "$T/again" "$T/tmp"
cat > "$T/bin/sysctl" <<'X'
#!/bin/bash
echo "$*" >> "$T/did"
case $2 in *input_status) echo "transfers=$(cat "$T/minute")" ;; *camera_status) echo "rc=0" ;; *display_sleep) echo ${OFF:-0} ;; *) echo "value of $2" ;; esac
X
printf '#!/bin/bash\necho $(($(cat "$T/minute") + 1)) > "$T/minute"\n' > "$T/bin/sleep"
for name in sw_vers vm_stat uptime; do printf '#!/bin/bash\necho %s\n' $name > "$T/bin/$name"; done
cat > "$T/bin/sync" <<'X'
#!/bin/bash
f=$(ls "$HARDWARE_LOG_DIRECTORY"/start-*.log | sort | tail -1)
tail -1 "$f" | sed -n 's/^== reading \([^ ]*\) .*/sync \1/p' >> "$T/did"
X
chmod +x "$T"/bin/*
run() {     # run DIRECTORY LIMIT
    : > "$T/did"; echo 0 > "$T/minute"
    TMPDIR=$T/tmp HARDWARE_LOG_DIRECTORY=$1 HARDWARE_LOG_ROUNDS=62 HARDWARE_LOG_LIMIT=$2 HARDWARE_LOG_PATH="$T/bin:/usr/bin:/bin" sh package/hardware-log/hardware-log.sh
}
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "WRONG $1"; echo "  want $2"; echo "  got  $3"; touch "$T/failed"; fi; }
newest() { ls -1 "$1" | grep '^start-' | sort | tail -1; }
for i in $(seq 10 40); do touch "$T/log/start-202601$i-000000.log"; done; touch "$T/log/other.txt"
run "$T/log" 6000000; f=$T/log/$(newest "$T/log")
check "wait well past the previous stop" "== waiting 75 seconds before first sample" "$(head -1 "$f")"
check "first marker reaches disk before the read" "sync system" "$(grep -vm1 '^-n kern.bootargs$' "$T/did")"
check "one marker per first-round driver read, with a shared display guard" "yes" "$(awk '
    /^sync / { pending=$2; next }
    /^-n hw\.opd2404_/ {
        sub(/^hw\.opd2404_/, "", $2)
        if (pending == "display_sleep+dpu_power" && $2=="display_sleep") {pending="dpu_power"; next}
        if (pending!=$2) exit 1
        pending=""
        if ($2=="wifi_log") {print "yes"; exit}
    }' "$T/did")"
check "only first round has markers" "1" "$(grep -c '^== reading input_status ' "$f")"
check "first round ended" "1" "$(grep -c '^== first sample finished ' "$f")"
sed '/^== reading usb_status /q' "$f" > "$T/cut"
check "detect interruption before the USB read" "1" "$(python3 scripts/read_hardware_log.py "$T/cut" | grep -c 'last saved marker before usb_status')"
check "complete first round" "0" "$(python3 scripts/read_hardware_log.py "$f" | grep -c 'incomplete')"
check "everything at 0, 1, 3, 10 and 60 minutes" "0 1 3 10 60" "$(sed -n 's/^== all, minute \([0-9]*\),.*/\1/p' "$f" | paste -sd' ')"
check "what may have changed every 5 minutes" "5 15 20 25 30 35 40 45 50 55" "$(sed -n 's/^== changed, minute \([0-9]*\),.*/\1/p' "$f" | paste -sd' ')"
check "an unchanged value is not repeated" "6" "$(grep -c '^-- camera_status' "$f")"
check "a changed one is" "15" "$(grep -c '^-- input_status' "$f")"
check "old records go, nothing else does" "20 1" "$(ls "$T/log" | grep -c '^start-') $(ls "$T/log" | grep -c other)"
check "never reads the values that touch hardware without a clock" "0" "$(grep -cE 'dpu_regs|dpu_dump|dpu_detach|sgi_probe' "$T/did")"
check "never writes a value" "0" "$(grep -c '=' "$T/did")"
check "leaves nothing behind" "" "$(ls "$T/tmp")"
missing=$(sed -n '/^all="/,/"$/p' package/hardware-log/hardware-log.sh | tr -d '"' | sed 's/^all=//' | tr -s ' ' '\n' | while read -r v; do
    [ -z "$v" ] || grep -q "opd2404_$v, CTLTYPE" package/KernelSupport.c || echo "$v"; done)
check "the kernel has every value" "" "$missing"
check "the display's clocks are read with the screen on" "5" "$(grep -c '^-n hw\.opd2404_dpu_power$' "$T/did")"
export OFF=1; run "$T/again" 6000000
check "and not with it off" "0" "$(grep -c '^-n hw\.opd2404_dpu_power$' "$T/did")"
unset OFF; run "$T/small" 3000
check "the size is limited" "yes" "$([ "$(stat -c %s "$T/small/$(newest "$T/small")")" -lt 12000 ] && echo yes)"
# The test image that returns to fastboot: only with its argument (all runs above had none) and only when the kernel took the mark.
check "no restart without the argument" "0" "$(ls "$T" | grep -c '^restarted')"
cat > "$T/bin/sysctl" <<'X'
#!/bin/bash
case "$*" in "-n kern.bootargs") echo "a=1 opd2404-hang-watch=1 b=2" ;; "-n hw.opd2404_restart_to_fastboot") echo "$MARK" ;; esac
X
printf '#!/bin/bash\necho "$*" > "$T/restarted"\n' > "$T/bin/shutdown"; chmod +x "$T/bin/shutdown"; mkdir "$T/watch"
export MARK=-4; run "$T/watch" 6000000
check "a refused mark: no restart" "0" "$(ls "$T" | grep -c '^restarted')"
export MARK=1; run "$T/watch" 6000000
check "an accepted mark: restart" "-r now" "$(cat "$T/restarted" 2>/dev/null)"
# The reader (scripts/read_hardware_log.py): one record where all is well, one where nothing is, one that says nothing.
judged() { printf -- "$1" > "$T/record"; python3 scripts/read_hardware_log.py "$T/record" | sed -n 's/^  \(ok\|LOOK\|--\) .*/\1/p' | paste -sd' '; }
link='OPD2404 ath12k link: power_save=%s lost=%s result=0 offers wifi6 160MHz; in use he=1 eht=0 %sMHz at 5180; country no80=0 no160=0 no320=1 nohe=0 noeht=0; ps=1\n'
touch='gpi=%s gpi_error=0 gpi_transfers=9 gpi_failures=0 fw_load_ms=9\n'
check "the reader, all well" "ok -- ok ok ok ok --" "$(judged "-- input_status\n$(printf "$touch" 1)\n-- random\nfed=256 bytes result=good\n-- charger_status\nceil_icl=0 batt_cycles=41 cmd=0/0\n-- wifi_status\n$(printf "$link" 1 0 160)\n")"
check "the reader, trouble" "LOOK -- LOOK LOOK LOOK LOOK --" "$(judged "-- input_status\n$(printf "$touch" 3)\n-- random\nfed=0 bytes result=stuck\n-- charger_status\nceil_icl=0 batt_cycles=0 cmd=0/0\n-- wifi_status\n$(printf "$link" 2 3 40)\n")"
check "the reader, nothing recorded" "LOOK -- -- -- -- -- --" "$(judged "-- uptime\n1\n")"
check "a recovered error still needs inspection" "LOOK -- -- -- ok -- --" "$(judged "-- input_status\ngpi=1 gpi_error=0 gpi_transfers=20 gpi_failures=1\n-- charger_status\nbatt_cycles=41 cc_source=oem\n")"
check "no cycles yet is right when the gauge's full charge fits" "LOOK -- -- -- ok -- --" "$(judged "-- charger_status\nbatt_cycles=0 cc_source=oem gauge_left=5100 gauge_full=9491\n")"
check "and not when it does not" "LOOK -- -- -- LOOK -- --" "$(judged "-- charger_status\nbatt_cycles=0 cc_source=oem gauge_left=0 gauge_full=0\n")"
check "a fallback value does not validate the OEM query" "LOOK -- -- -- LOOK -- --" "$(judged "-- charger_status\nbatt_cycles=41 cc_source=fallback\n")"
[ ! -e "$T/failed" ] || exit 1
echo "all right"
