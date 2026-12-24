#!/bin/bash
# standby_log.sh SECONDS: writes the battery, cover, screen and sleep state every 5 seconds to /tmp/standby.log. A gap in the times is a sleep.
exec 2>/dev/null
n=$(($1 / 5)); f=/tmp/standby.log; : > $f
/usr/bin/log stream --style compact --predicate 'process == "kernel" AND (eventMessage CONTAINS "PMRD" OR eventMessage CONTAINS "OPD2404 Hall" OR eventMessage CONTAINS "system wake events" OR eventMessage CONTAINS "Wake reason" OR eventMessage CONTAINS "didn'"'"'t complete" OR eventMessage CONTAINS "slow")' > /tmp/standby-kernel.log &
l=$!
for ((i = 0; i < n; i++)); do
    c=$(sysctl -n hw.opd2404_charger_status | tr ' ' '\n' | grep -E '^(online|soc|uah|batt_ua|batt_uv)=' | tr '\n' ' ')
    h=$(sysctl -n hw.opd2404_sensors_status | grep -oE '(raw|closed|chg)=[0-9]+' | tr '\n' ' ')
    s=$(sysctl -n hw.opd2404_sleep_status | tr ' ' '\n' | grep -E '^(entries|asleep_ms|hall_wakes|pwr_wakes|spur_hall|last_intid|last_reason|will_sleep|has_woken|unarmed)=' | tr '\n' ' ')
    a=$(pmset -g assertions | sed -nE 's/^ *pid ([0-9]+\([^)]*\)).* (Prevent[A-Za-z]*|NoIdle[A-Za-z]*|BackgroundTask|NetworkClientActive) named: "([^"]{0,40}).*/\1:\2:\3/p' | tr '\n' ';')
    echo "$(date '+%H:%M:%S') dark=$(sysctl -n hw.opd2404_display_sleep) $c$h$s| $a" >> $f
    sleep 5
done
kill $l
