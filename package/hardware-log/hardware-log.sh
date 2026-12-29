#!/bin/sh
# Keeps what the drivers say about themselves, one file for each start of the tablet, so that a fault can be found later without a
# computer at hand. Only reads the drivers. All values at 0, 1, 3 and 10 minutes after the initial delay and then every hour; the ones that
# show a fault every 5 minutes, and of those only what changed. scripts/tablet_logs.sh fetches the files.
PATH=${HARDWARE_LOG_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
directory=${HARDWARE_LOG_DIRECTORY:-/private/var/log/unixnu-hardware}
# touch-streams stopped at 40.367 s. Keep the first reads well past that point but within the 160 s boot trace.
first=${HARDWARE_LOG_FIRST:-75}
rounds=${HARDWARE_LOG_ROUNDS:-0} pause=${HARDWARE_LOG_PAUSE:-60} limit=${HARDWARE_LOG_LIMIT:-6000000} keep=20
# Left out on purpose: dpu_regs, dpu_dump and dpu_detach read the display's registers, which may be without a clock; sgi_probe sends an interrupt.
all="last_reset random hw_probe psci_status input_status sensors_status camera_status audio_status bluetooth_status wifi_status usb_status dp_status
    charger_status smc_status thermal_status shell_status cpufreq_status cpu_idle sched_status sleep_status watchdog_status buttons_status backlight_status
    display_pacing dpu_power iris33_status ufs_stats ufs_mcq ufs_ice ufs_wb aks_status haptics_status pencil_status
    panel_hz gpu_min_level gpu_max_level display_sleep wifi_log"
often="input_status camera_status charger_status thermal_status sleep_status ufs_stats usb_status"

umask 022
mkdir -p "$directory" || exit 1
file=$directory/start-$(date +%Y%m%d-%H%M%S).log
ls -1 "$directory" | grep '^start-.*\.log$' | sort -r | tail -n +$keep | while read -r old; do rm -f "${directory:?}/${old:?}"; done
echo "== waiting $first seconds before first sample" > "$file" || exit 1
sleep "$first"
# A test image for the search of a stop during the start (PadUfsBootTrace.inc): back to fastboot, but only if the kernel confirms the mark.
case " $(sysctl -n kern.bootargs) " in *" opd2404-hang-watch=1 "*)
    sysctl -w hw.opd2404_restart_to_fastboot=1 >> "$file" 2>&1
    [ "$(sysctl -n hw.opd2404_restart_to_fastboot)" = 1 ] || { echo "== hang watch: fastboot refused, no restart" >> "$file"; exit 1; }
    echo "== hang watch: restart to fastboot $(date +%T)" >> "$file"; sync
    exec shutdown -r now ;;
esac
work=$(mktemp -d "${TMPDIR:-/tmp}/hardware-log.XXXXXX") || exit 1
trap 'rm -rf "${work:?}"' EXIT
trap 'exit 0' TERM INT

note() { [ "$(wc -c < "$file")" -lt "$limit" ] && cat >> "$file"; }
# The first round writes directly to the file. A pipe to note could still hold the marker when sync runs.
before_read() {
    [ "$n" = 0 ] || return 0
    printf '== reading %s %s\n' "$1" "$(date +%T)"
    sync
}
values() {      # values NAMES: every value; changed values only with a second argument
    for name in $1; do
        if [ "$n" = 0 ] && [ "$(wc -c < "$file")" -ge "$limit" ]; then return; fi
        # The display's clock registers only while the screen is on.
        if [ "$name" = dpu_power ]; then
            before_read display_sleep+dpu_power
            [ "$(sysctl -n hw.opd2404_display_sleep 2>/dev/null)" = 0 ] || continue
        else
            before_read "$name"
        fi
        value=$(sysctl -n "hw.opd2404_$name" 2>&1 | tr -d '\000')
        if [ -n "$2" ]; then
            printf '%s\n' "$value" > "$work/now"
            cmp -s "$work/now" "$work/$name" && continue
            mv "$work/now" "$work/$name"
        fi
        printf -- '-- %s\n%s\n' "$name" "$value"
    done
}
sample() {
    echo "== all, minute $n, $(date '+%F %T')"; uptime; vm_stat; values "$all"
    echo "-- crash reports"; ls -t /Library/Logs/DiagnosticReports 2>/dev/null | head -15
}
n=0
{ echo "== start of the record $(date '+%F %T')"; uname -v; sw_vers
  before_read system
  sysctl -n kern.bootargs kern.boottime hw.memsize hw.ncpu; } >> "$file" 2>&1
while :; do
    full=
    case $n in 0|1|3|10) full=1 ;; *) [ $((n % 60)) = 0 ] && full=1 ;; esac
    if [ -n "$full" ]; then
        if [ "$n" = 0 ]; then
            sample >> "$file" 2>&1
            echo "== first sample finished $(date +%T)" >> "$file"
        else
            sample 2>&1 | note
        fi
        sync
    elif [ $((n % 5)) = 0 ]; then
        { echo "== changed, minute $n, $(date '+%F %T')"; values "$often" changed; } 2>&1 | note
    fi
    n=$((n + 1))
    [ "$rounds" = 0 ] || [ $n -lt "$rounds" ] || break
    sleep "$pause"
done
