#!/bin/bash
# bash tests/startup.sh: runs package/startup/startup.sh against a made-up launchd. Nothing here touches a real system.
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; export T
mkdir -p "$T/bin" "$T/job" "$T/private/var/db" "$T/private/var/log"; cp package/startup/startup.sh "$T/job"
cat > "$T/bin/launchctl" <<'S'
#!/bin/bash
name=${2#system/}
case $1 in
    print) case $name in run*) printf 'x = {\n\tpid = 7\n}\n';; idle*|kept*) printf 'x = {\n\tstate = spawn scheduled\n\tlast pid = 3\n}\n';; *) exit 113;; esac;;
    bootout) echo "$*" >> "$T/did"; case $name in kept*) exit 150;; esac;;
    *) echo "$*" >> "$T/did";;
esac
S
printf '#!/bin/bash\nn=$(($(cat "$T/n" 2>/dev/null || echo 0) + 1)); echo $n > "$T/n"; [ $n -gt ${LATE:-0} ] && printf "start -0: off=x\\npanic: none\\n" || echo pending\n' > "$T/bin/sysctl"
chmod +x "$T"/bin/*
run() { rm -f "$T/did" "$T/n"; STARTUP_ROOT=$T STARTUP_PAUSE=0 STARTUP_PATH="$T/bin:/usr/bin:/bin" sh "$T/job/startup.sh" > "$T/out" 2>&1; }
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "WRONG $1"; echo "  want $2"; echo "  got  $3"; touch "$T/failed"; fi; }
did() { paste -sd';' "$T/did"; }
record=$T/private/var/log/unixnu-last-reset.log
printf '# words of a comment\nrun.a\nidle.b  # why\n\nkept.c\ngone.d\n' > "$T/job/disabled-services"
LATE=3 run
check "disables all, removes only what does not run" "disable system/run.a;disable system/idle.b;bootout system/idle.b;disable system/kept.c;bootout system/kept.c;disable system/gone.d" "$(did)"
check "waits for the kernel" "4" "$(cat "$T/n")"
check "notes the reason" "start -0: off=x panic: none" "$(grep -v '^==' "$record" | paste -sd' ')"
printf 'gone.d\n' > "$T/job/disabled-services"; run
check "a removed name is enabled again" "enable system/run.a;enable system/idle.b;enable system/kept.c;disable system/gone.d" "$(did)"
check "one entry for each start" "2" "$(grep -c '^== started' "$record")"
LATE=1000 run
check "goes on without an answer" "the kernel does not say" "$(tail -1 "$record")"
yes line | head -2000 > "$record"; run
check "the record stays small" "403" "$(wc -l < "$record")"
cp package/startup/disabled-services "$T/job/"; run
check "the real list" "3" "$(grep -c '^disable system/com\.apple\.' "$T/did")"
[ ! -e "$T/failed" ] || exit 1
echo "all right"
