#!/bin/bash
# bash tests/power_guard.sh: runs package/power-guard/power-guard.sh against made-up batteries. Nothing here touches a real system.
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir "$T/bin"
cat > "$T/bin/sysctl" <<'S'
#!/bin/bash
case "$*" in
    *charger_status) n=$(($(cat "$T/n" 2>/dev/null || echo 0) + 1)); echo $n > "$T/n"; sed -n "${n}p" "$T/battery";;
    *display_sleep) echo 1;;
    *=*) echo "set $*" >> "$T/did";;
esac
S
printf '#!/bin/bash\necho "shutdown $*" >> "$T/did"\n' > "$T/bin/shutdown"
printf '#!/bin/bash\necho "caffeinate $*" | sed "s/-w [0-9]*/-w PID/" >> "$T/did"\ntrap "echo caffeinate-end >> $T/did; exit" TERM\nfor i in $(seq 200); do sleep 0.05; done\n' > "$T/bin/caffeinate"
printf '#!/bin/bash\nexit 0\n' | tee "$T/bin/sync" "$T/bin/pmset" > "$T/bin/ioreg"; chmod +x "$T"/bin/*; export T
check() {       # NAME, EXPECTED (lines joined by ;), battery lines on stdin
    cat > "$T/battery"; rm -f "$T/n" "$T/did"; touch "$T/did"
    POWER_GUARD_PATH="$T/bin:/usr/bin:/bin" POWER_GUARD_ROUNDS=$(wc -l < "$T/battery") POWER_GUARD_PAUSE=0.15 sh package/power-guard/power-guard.sh > /dev/null
    sleep 0.2; local got; got=$(LC_ALL=C sort "$T/did" | paste -sd';')
    if [ "$got" = "$2" ]; then echo "ok    $1"; else echo "WRONG $1"; echo "  want $2"; echo "  got  $got"; touch "$T/failed"; fi; pkill -f "$T/bin/caffeinate"; sleep 0.3
}
W="set hw.opd2404_sleep_wake_after"
yes "x soc=0 batt_uv=0 online=0 y" | head -6 | check "no report from the battery yet" ""
yes "x soc=8044 batt_uv=4212766 online=0 y" | head -5 | check "80 % on battery: one long timer" "$W=86400"
yes "x soc=1500 batt_uv=3700000 online=0 y" | head -3 | check "15 %: 12000 s" "$W=12000"
yes "x soc=400 batt_uv=3600000 online=0 y" | head -3 | check "4 %: every 15 minutes" "$W=900"
{ yes "x soc=5000 batt_uv=3900000 online=1 y" | head -3; yes "x soc=5000 batt_uv=3900000 online=0 y" | head -2; } | check "awake while charging, free after" "caffeinate -i -w PID;caffeinate-end;$W=54000"
yes "x soc=150 batt_uv=3500000 online=0 y" | head -3 | check "empty, three looks: not yet" "caffeinate -i -t 120;$W=900"
yes "x soc=150 batt_uv=3500000 online=0 y" | head -5 | check "empty, four looks: shut down once" "caffeinate -i -t 120;$W=900;shutdown -h now"
yes "x soc=900 batt_uv=3250000 online=0 y" | head -4 | check "voltage too low" "caffeinate -i -t 120;$W=4800;shutdown -h now"
yes "x soc=150 batt_uv=3700000 online=1 y" | head -5 | check "almost empty but charging" "caffeinate -i -w PID;caffeinate-end;$W=900"
[ ! -e "$T/failed" ] || exit 1
echo "all right"
