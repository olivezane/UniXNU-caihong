#!/bin/bash
# bash tests/startup.sh: runs package/startup/startup.sh against a made-up system. Nothing here touches a real one.
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; export T
mkdir -p "$T/bin" "$T/private/var/db" "$T/private/var/log"
printf '#!/bin/bash\necho "$*" >> "$T/did"\n' > "$T/bin/launchctl"
printf '#!/bin/bash\n[ "$1" = -w ] && { echo "$*" >> "$T/did"; exit 0; }\nn=$(($(cat "$T/n" 2>/dev/null || echo 0) + 1)); echo $n > "$T/n"; [ $n -gt ${LATE:-0} ] && printf "start -0: off=x\\npanic: none\\n" || echo pending\n' > "$T/bin/sysctl"
chmod +x "$T"/bin/*
run() { rm -f "$T/did" "$T/n"; touch "$T/did"; STARTUP_ROOT=$T STARTUP_PAUSE=0 STARTUP_PATH="$T/bin:/usr/bin:/bin" sh package/startup/startup.sh > "$T/out" 2>&1; }
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "WRONG $1"; echo "  want $2"; echo "  got  $3"; touch "$T/failed"; fi; }
record=$T/private/var/log/unixnu-last-reset.log
touch "$T/private/var/db/org.unixnu.disabled-services"; export LATE=3; run
check "enables what the test images disabled" "3" "$(grep -c '^enable system/com\.apple\.' "$T/did")"
check "waits for the kernel" "4" "$(cat "$T/n")"
check "notes the reason" "start -0: off=x panic: none" "$(grep -v '^==' "$record" | paste -sd' ')"
LATE=0; run
check "only once, but the picture turns at every start" "-w hw.opd2404_rotate=1" "$(cat "$T/did")"
check "one entry for each start" "2" "$(grep -c '^== started' "$record")"
touch "$T/private/var/db/org.unixnu.no-auto-rotate"; run
check "does not turn the picture when told so" "" "$(cat "$T/did")"
rm "$T/private/var/db/org.unixnu.no-auto-rotate"; run
check "and turns it again" "-w hw.opd2404_rotate=1" "$(cat "$T/did")"
LATE=1000; run
check "goes on without an answer" "the kernel does not say" "$(tail -1 "$record")"
LATE=0; yes line | head -2000 > "$record"; run
check "the record stays small" "403" "$(wc -l < "$record")"
app="$T/Library/Application Support/UniXNU/Fastboot/Fastboot.app/Contents"
mkdir -p "$T/Applications" "$app/MacOS" "$app/Resources"; echo one > "$app/MacOS/Fastboot"; echo p > "$app/Info.plist"; echo i > "$app/Resources/Fastboot.icns"; run
check "installs the app" "one" "$(cat "$T/Applications/Fastboot.app/Contents/MacOS/Fastboot")"
rm -rf "$T/Applications/Fastboot.app"; run
check "stays away when it was deleted" "" "$(ls "$T/Applications")"
echo two > "$app/MacOS/Fastboot"; run; echo three > "$app/MacOS/Fastboot"; run
check "a new version replaces the old one" "three Fastboot.app" "$(cat "$T/Applications/Fastboot.app/Contents/MacOS/Fastboot") $(ls "$T/Applications")"
mkdir -p "$T/Library/Input Methods/TouchKeyboard.app" "$T/Library/Input Methods/Squirrel.app"; run
check "removes the keyboard that could not type, and only that" "Squirrel.app" "$(ls "$T/Library/Input Methods")"
[ ! -e "$T/failed" ] || exit 1
echo "all right"
