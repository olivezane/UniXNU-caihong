#!/bin/sh
# Once at every start, as root: notes why the tablet started again.
PATH=${STARTUP_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
root=${STARTUP_ROOT:-}
applied=$root/private/var/db/org.unixnu.disabled-services
record=$root/private/var/log/unixnu-last-reset.log
date

# Two test images of 2026-12-25 disabled services here, which did not help. Undone once; the kernel handles them (deny-exec).
if [ -f "$applied" ]; then
    for name in com.apple.prngseedd com.apple.mobileactivationd com.apple.security.cryptexd; do launchctl enable "system/$name"; done
    rm -f "$applied" "$applied.new"
fi

# The kernel reads the reason a few seconds after the storage is there, long before this runs.
tries=0
while reason=$(sysctl -n hw.opd2404_last_reset 2>/dev/null); [ -z "$reason" ] || [ "$reason" = pending ]; do
    tries=$((tries + 1)); [ $tries -lt 30 ] || { reason="the kernel does not say"; break; }
    sleep "${STARTUP_PAUSE:-1}"
done
{ tail -n 400 "$record" 2>/dev/null; echo "== started $(date '+%Y-%m-%d %H:%M:%S')"; printf '%s\n' "$reason"; } > "$record.new" &&
    mv "$record.new" "$record" && echo "reason noted in $record"
