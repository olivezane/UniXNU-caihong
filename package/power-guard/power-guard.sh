#!/bin/sh
# Three things macOS does not do on this tablet by itself, checked every 15 seconds:
# 1. An almost empty battery shuts macOS down properly. Otherwise it runs until the power fails, which can damage files and harms the
#    battery. A computer's USB port gives less than the tablet uses, so "connected" alone does not prevent it.
# 2. After the idle time of System Settings (pmset displaysleep, 0 = never) the screen goes off, the way the power key does it. The power
#    key or a touch turns it on again. The kernel keeps macOS's own display sleep away (opd2404-keepawake).
# 3. Standby (system sleep: the cores are off; no network, no sound) once the screen has been off for the minutes in
#    /Users/Shared/UniXNU/standby (1 to 60, 0 = never, no file = 5). Not on a charger, not while a program asks the system to stay awake
#    (sound does), not with network traffic or an SSH session. The power key or the cover ends it; every half hour it wakes in the dark
#    for the battery. macOS's own idle sleep is kept away, because it knows nothing of these conditions.
#    The log gets the charge (uah) before and after, so the use can be calculated.
PATH=${POWER_GUARD_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
rounds=${POWER_GUARD_ROUNDS:-0} pause=${POWER_GUARD_PAUSE:-15}

field() { printf '%s' "$1" | tr ' ' '\n' | sed -n "s/^$2=//p" | head -1; }
number() { case "$1" in ''|*[!0-9]*) return 1 ;; esac; }
woken() { field "$(sysctl -n hw.opd2404_sleep_status 2>/dev/null)" has_woken; }
[ "$rounds" -gt 0 ] || caffeinate -i -w $$ &

low=0 n=0 last=0 dark=0 bytes=0 active=$(date +%s)
while :; do
    b=$(sysctl -n hw.opd2404_charger_status 2>/dev/null)
    soc=$(field "$b" soc) uv=$(field "$b" batt_uv) online=$(field "$b" online)
    # soc is in hundredths of a percent. Before the first report of the battery everything is 0.
    empty=
    if number "$soc" && number "$uv" && [ "$uv" -gt 2000000 ]; then
        [ "$online" = 0 ] && { [ "$soc" -le 200 ] || [ "$uv" -lt 3300000 ]; } && empty=1
        [ "$soc" -le 200 ] && [ "$uv" -lt 3400000 ] && empty=1
    fi
    if [ -n "$empty" ]; then
        low=$((low + 1))
        [ $low = 1 ] && echo "$(date) battery low: soc=$soc uv=$uv online=$online"
        if [ $low -ge 4 ]; then
            echo "$(date) shutting down: soc=$soc uv=$uv online=$online"; sync
            shutdown -h now
            low=-20   # five minutes until the next try
        fi
    else low=0; fi

    # A screen that was off at the last look, or a clock set back, counts as use.
    now=$(date +%s) off=$(sysctl -n hw.opd2404_display_sleep 2>/dev/null)
    [ "$off" = 0 ] && [ "$last" = 0 ] && [ "$now" -ge "$active" ] || active=$now
    [ "$off" = "$last" ] || echo "$(date) screen off=$off: soc=$soc uah=$(field "$b" uah) online=$online"
    last=$off
    if [ "$off" = 0 ] && [ $((now - active)) -ge 60 ]; then
        minutes=$(pmset -g 2>/dev/null | sed -n 's/^ *displaysleep *\([0-9]*\).*/\1/p')
        if number "$minutes" && [ "$minutes" -gt 0 ] && [ $((now - active)) -ge $((minutes * 60)) ]; then
            idle=$(ioreg -w0 -r -c IOHIDSystem -d1 2>/dev/null | sed -n 's/.*"HIDIdleTime" = \([0-9]*\).*/\1/p' | head -1)
            # A film or a video call asks for the display.
            if number "$idle" && [ $((idle / 1000000000)) -ge $((minutes * 60)) ] &&
               ! pmset -g assertions | grep -qE '(PreventUserIdleDisplaySleep|NoDisplaySleepAssertion) named:'; then
                echo "$(date) idle for $minutes min: screen off"
                sysctl hw.opd2404_display_sleep=1 >/dev/null
                last=1
            fi
        fi
    fi

    standby=$(head -c 8 "${POWER_GUARD_STANDBY:-/Users/Shared/UniXNU/standby}" 2>/dev/null | tr -cd '0-9')
    standby=${standby:-5}
    before=$bytes
    bytes=$(netstat -ibn 2>/dev/null | awk '$1 ~ /^en/ && $3 ~ /Link/ { sum += $(NF-4) + $(NF-1) } END { printf "%.0f", sum }')
    if [ "$standby" -ge 1 ] && [ "$standby" -le 60 ] && [ "$off" = 1 ] && [ "$online" = 0 ] && number "$soc" && [ "$soc" -gt 500 ] &&
       number "$bytes" && [ $((bytes - before)) -ge 0 ] && [ $((bytes - before)) -lt $((pause * 20000)) ] &&
       ! netstat -anp tcp 2>/dev/null | awk '$4 ~ /[.]22$/ && $6 == "ESTABLISHED" { found = 1 } END { exit !found }' &&
       ! pmset -g assertions | grep -E '(PreventUserIdleSystemSleep|PreventSystemSleep|NoIdleSleepAssertion) named:' | grep -qvE '\((caffeinate|powerd)\)'; then
        dark=$((dark + 1))
        if [ $((dark * pause)) -ge $((standby * 60)) ]; then
            count=$(woken)
            echo "$(date) standby: soc=$soc uah=$(field "$b" uah) uv=$uv"; sync
            if sysctl hw.opd2404_sleep_test=1800 >/dev/null; then
                # The system stops within a few seconds and this goes on after it woke.
                i=0
                while [ "$(woken)" = "$count" ] && [ $i -lt 60 ]; do i=$((i + 1)); sleep 1; done
                sleep 3   # the battery reports every few seconds
                b=$(sysctl -n hw.opd2404_charger_status 2>/dev/null)
                echo "$(date) awake: soc=$(field "$b" soc) uah=$(field "$b" uah) screen off=$(sysctl -n hw.opd2404_display_sleep)"
                sysctl -n hw.opd2404_sleep_status | sed 's/^/    /'
                # Woken by the time it is still dark: two more looks at the battery, then on.
                dark=$((standby * 60 / pause - 2))
            else dark=0; fi
        fi
    else dark=0; fi
    n=$((n + 1)); [ "$rounds" -gt 0 ] && [ $n -ge "$rounds" ] && break
    sleep "$pause"
done
