#!/bin/sh
# Once at every start, as root: puts Fastboot.app into /Applications and notes why the tablet started again.
PATH=${STARTUP_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
root=${STARTUP_ROOT:-}
applied=$root/private/var/db/org.unixnu.disabled-services
record=$root/private/var/log/unixnu-last-reset.log
date

# Older test images disabled these services. Turn them on again, once: the kernel decides which of them may run (deny-exec).
if [ -f "$applied" ]; then
    for name in com.apple.prngseedd com.apple.mobileactivationd com.apple.security.cryptexd; do launchctl enable "system/$name"; done
    rm -f "$applied" "$applied.new"
fi

# Once for each version of the app, so that it stays away when the owner throws it into the bin.
app="$root/Library/Application Support/UniXNU/Fastboot/Fastboot.app"
have=$root/private/var/db/org.unixnu.fastboot-app
version=$(cat "$app/Contents/MacOS/Fastboot" "$app/Contents/Info.plist" "$app/Contents/Resources/Fastboot.icns" "$app/Contents/_CodeSignature/CodeResources" 2>/dev/null | cksum)
if [ -f "$app/Contents/MacOS/Fastboot" ] && [ "$version" != "$(cat "$have" 2>/dev/null)" ]; then
    target=$root/Applications/Fastboot.app
    rm -rf "$target.new"
    if cp -R "$app" "$target.new" && rm -rf "$target" && mv "$target.new" "$target"; then
        printf '%s\n' "$version" > "$have"
        echo "Fastboot.app installed"
    fi
fi

# The on-screen keyboard came with two images of 2026-12-30 and could not type from there. It is in the owner's own folder now (scripts/install_touch_keyboard.sh).
rm -rf "$root/Library/Input Methods/TouchKeyboard.app" "$root/private/var/db/org.unixnu.touchkeyboard-app"

# The picture turns with the tablet, unless this file is there: sudo touch /private/var/db/org.unixnu.no-auto-rotate
if [ ! -f "$root/private/var/db/org.unixnu.no-auto-rotate" ]; then
    sysctl -w hw.opd2404_rotate=1 >/dev/null 2>&1 && echo "the picture turns with the tablet"
fi

# The kernel reads the reason a few seconds after the storage is there, long before this runs.
tries=0
while reason=$(sysctl -n hw.opd2404_last_reset 2>/dev/null); [ -z "$reason" ] || [ "$reason" = pending ]; do
    tries=$((tries + 1)); [ $tries -lt 30 ] || { reason="the kernel does not say"; break; }
    sleep "${STARTUP_PAUSE:-1}"
done
{ tail -n 400 "$record" 2>/dev/null; echo "== started $(date '+%Y-%m-%d %H:%M:%S')"; printf '%s\n' "$reason"; } > "$record.new" &&
    mv "$record.new" "$record" && echo "reason noted in $record"
