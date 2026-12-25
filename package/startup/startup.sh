#!/bin/sh
# Once at every start, as root: keeps the services in "disabled-services" off and notes why the tablet started again.
# To enable all services by hand: sudo launchctl enable system/NAME for each name, and remove org.unixnu.startup.plist.
PATH=${STARTUP_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
root=${STARTUP_ROOT:-}
here=$(dirname "$0")
applied=$root/private/var/db/org.unixnu.disabled-services
record=$root/private/var/log/unixnu-last-reset.log
date

names=$(sed -e 's/#.*//' "$here/disabled-services" | tr -s ' \t' '\n\n' | grep .)
for name in $(cat "$applied" 2>/dev/null); do
    printf '%s\n' "$names" | grep -qxF "$name" || { launchctl enable "system/$name" && echo "enabled again: $name"; }
done
for name in $names; do
    launchctl disable "system/$name" || { echo "could not disable: $name"; continue; }
    # "disable" counts from the next start. Until then a service that is between two attempts can be removed; a running one stays.
    state=$(launchctl print "system/$name" 2>/dev/null) || { echo "off: $name"; continue; }
    if printf '%s\n' "$state" | grep -q '^[[:space:]]*pid = '; then echo "off from the next start (running): $name"
    elif launchctl bootout "system/$name" 2>/dev/null; then echo "off: $name"
    else echo "off from the next start (launchd refused to remove it): $name"; fi
done
printf '%s\n' "$names" > "$applied.new" && mv "$applied.new" "$applied"

# The kernel reads the reason a few seconds after the storage is there, long before this runs.
tries=0
while reason=$(sysctl -n hw.opd2404_last_reset 2>/dev/null); [ -z "$reason" ] || [ "$reason" = pending ]; do
    tries=$((tries + 1)); [ $tries -lt 30 ] || { reason="the kernel does not say"; break; }
    sleep "${STARTUP_PAUSE:-1}"
done
{ tail -n 400 "$record" 2>/dev/null; echo "== started $(date '+%Y-%m-%d %H:%M:%S')"; printf '%s\n' "$reason"; } > "$record.new" &&
    mv "$record.new" "$record" && echo "reason noted in $record"
