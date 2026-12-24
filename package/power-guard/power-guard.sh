#!/bin/sh
# Things macOS does not do on this tablet by itself, checked every 15 seconds:
# 1. An almost empty battery shuts macOS down properly. Otherwise it runs until the power fails, which can damage files and harms the
#    battery. A computer's USB port gives less than the tablet uses, so "connected" alone does not prevent it.
# 2. After the idle time of System Settings (pmset displaysleep, 0 = never) the screen goes off, the way the power key does it. The power
#    key or a touch turns it on again. The kernel keeps macOS's own display sleep away (opd2404-keepawake).
# 3. On battery macOS sleeps by itself some minutes after the screen went off, and then nobody looks at the battery. The kernel wakes the
#    tablet with a dark screen before the charge can have run out (a standby takes about 0.6 W, 1 W is assumed), for a look at it.
# 4. With a charger connected the tablet stays awake: the charging driver limits current and temperature and does not run in sleep.
PATH=${POWER_GUARD_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
rounds=${POWER_GUARD_ROUNDS:-0} pause=${POWER_GUARD_PAUSE:-15}

field() { printf '%s' "$1" | tr ' ' '\n' | sed -n "s/^$2=//p" | head -1; }
number() { case "$1" in ''|*[!0-9]*) return 1 ;; esac; }

low=0 n=0 last=0 active=$(date +%s) awake= wake=
trap '[ -z "$awake" ] || kill "$awake" 2>/dev/null' EXIT
trap 'exit 0' TERM INT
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
        [ $low = 1 ] && { echo "$(date) battery low: soc=$soc uv=$uv online=$online"; caffeinate -i -t 120 & }   # no sleep before the decision
        if [ $low -ge 4 ]; then
            echo "$(date) shutting down: soc=$soc uv=$uv online=$online"; sync
            shutdown -h now
            low=-20   # five minutes until the next try
        fi
    else low=0; fi

    if [ "$online" = 1 ]; then
        { [ -n "$awake" ] && kill -0 "$awake" 2>/dev/null; } || { caffeinate -i -w $$ & awake=$!; }
    elif [ "$online" = 0 ] && [ -n "$awake" ]; then kill "$awake" 2>/dev/null; awake=; fi
    if number "$soc" && number "$uv" && [ "$uv" -gt 2000000 ]; then
        next=$(((soc - 500) * 12)); [ $next -ge 900 ] || next=900; [ $next -le 86400 ] || next=86400
        next=$((next / 300 * 300))
        [ "$next" = "$wake" ] || { sysctl hw.opd2404_sleep_wake_after=$next >/dev/null 2>&1 && wake=$next; }
    fi

    # A screen that was off at the last look, or a clock set back, counts as use.
    now=$(date +%s) off=$(sysctl -n hw.opd2404_display_sleep 2>/dev/null)
    [ "$off" = 0 ] && [ "$last" = 0 ] && [ "$now" -ge "$active" ] || active=$now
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
    n=$((n + 1)); [ "$rounds" -gt 0 ] && [ $n -ge "$rounds" ] && break
    sleep "$pause"
done
