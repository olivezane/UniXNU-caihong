#!/bin/bash
# bash tests/pad_start_loop.sh: scripts/pad_start_loop.sh against made-up tools; no tablet.
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d) || exit 1; trap 'rm -rf "${T:?}"' EXIT; export T
mkdir -p "$T/p/scripts" "$T/bin"; cp scripts/pad_start_loop.sh "$T/p/scripts/"; echo '{"fastboot_serial": "TEST1", "excluded_serials": ["OTHER"]}' > "$T/p/device.json"
describe() { echo "{\"image_sha256\": \"$(sha256sum "$1" | cut -d' ' -f1)\", \"kernel_args\": [\"a=1 $2 b=2\"]}" > "${1%.img}.json"; }
echo x > "$T/image.img"; describe "$T/image.img" opd2404-hang-watch=1; echo y > "$T/plain.img"; describe "$T/plain.img" c=3
echo z > "$T/other.img"; cp "$T/image.json" "$T/other.json"; REAL=$(command -v python3); export REAL
cat > "$T/bin/fastboot" <<'F'
#!/bin/bash
case $1 in
    boot) echo $(($(cat "$T/n" 2>/dev/null || echo 0) + 1)) > "$T/n"; echo 3 > "$T/left" ;;
    devices) l=$(cat "$T/left" 2>/dev/null || echo 0); if [ "$l" -gt 0 ]; then echo $((l - 1)) > "$T/left"; else printf '%s\tfastboot\n' "${WHO:-TEST1}"; fi ;;
esac
F
printf '#!/bin/bash\n[ "$1" = -c ] && exec "$REAL" "$@"\necho "$2 $3" >> "$T/reader"\n[ "$2" != trace ] || cp "$T/record$(cat "$T/n")" "$3/trace.txt"\n' > "$T/bin/python3"; printf '#!/bin/bash\n[ "$(cat "$T/n")" != 2 ] || exec /bin/sleep 1\n' > "$T/bin/sleep"; chmod +x "$T"/bin/*
record() {   # record LAST_MS: records of this start up to LAST_MS, then one that an earlier start left
    for ms in 0 250 500 $1; do printf '##### PADBTR01 sector\nOPD2404 trace elapsed_ms=%s uptime_ms=%s\nOPD2404 hang-watch: pmic_wdt=1 tries=1 c4mask=0\n' $ms $((ms + 7000)); done
    printf '##### PADBTR01 sector\nOPD2404 trace elapsed_ms=150000 uptime_ms=999000\n'; }
record 118000 > "$T/record1"; record 40743 > "$T/record2"; record 118000 > "$T/record3"
run() { PATH="$T/bin:$PATH" START_LOOP_PAUSE=0 START_LOOP_LATE=0 bash "$T/p/scripts/pad_start_loop.sh" "$@"; }
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "WRONG $1"; echo "  want $2"; echo "  got  $3"; bad=1; fi; }
o=$(run "$T/image.img" 3 "$T/out")
check "three starts, the second stopped" "3 starts, 1 stopped" "$(echo "$o" | tail -1 | cut -d' ' -f3-)"
check "the owner is told" "1" "$(echo "$o" | grep -c "start 2: late, bring")"
check "a quick return does not hide a stop" "1" "$(echo "$o" | grep -c "start 2: STOPPED, record to 40743 pmic_wdt=1 tries=1")"
check "every record is read before the next start" "start |trace $T/out/start-2|run dmesg | grep \"PON log\"|fastboot " "$(sed -n 5,8p "$T/reader" | paste -sd'|')"
check "an image that would not come back" "2" "$(run "$T/plain.img" 1 "$T/o2" > /dev/null 2>&1; echo $?)"
check "a description of another image" "2" "$(run "$T/other.img" 1 "$T/o4" > /dev/null 2>&1; echo $?)"
export WHO=OTHER; check "another device is left alone" "3 1" "$(run "$T/image.img" 1 "$T/o3" > /dev/null 2>&1; r=$?; echo "$(cat "$T/n") $r")"
exit ${bad:-0}
