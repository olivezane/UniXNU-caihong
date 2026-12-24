#!/bin/sh
# power-guard.sh's standby rules with fake commands: sh tests/power_guard_standby.sh PATH/TO/power-guard.sh
guard=$1 fail=0
run() { # name, expected standbys, rounds, minutes, online, dark, bytes per round, ssh, assertion, soc
    d=$(mktemp -d) || exit 1
    mkdir "$d/bin"; printf '%s' "$4" > "$d/standby"; echo 0 > "$d/net"
    cat > "$d/bin/sysctl" <<END
#!/bin/sh
case "\$*" in
"-n hw.opd2404_charger_status") echo "pmic soc=${10} batt_uv=3900000 uah=5 online=$5 x";;
"-n hw.opd2404_display_sleep") echo $6;;
"-n hw.opd2404_sleep_status") echo "sleep: has_woken=\$(cat $d/slept 2>/dev/null | wc -l) prep=0";;
hw.opd2404_sleep_test=*) echo "\$1" >> $d/slept;;
esac
END
    cat > "$d/bin/netstat" <<END
#!/bin/sh
case "\$1" in
-ibn) v=\$((\$(cat $d/net) + $7)); echo \$v > $d/net
  echo "Name Mtu Network Address Ipkts Ierrs Ibytes Opkts Oerrs Obytes Coll"; echo "lo0 16384 <Link#1> 4 0 9\$v 4 0 9\$v 0"; echo "en0 1500 <Link#2> 02:00:00:00:00:01 9 0 \$v 9 0 5 0"; echo "en0 1500 192.168.1 192.168.1.5 9 - 77\$v 9 - 5 -";;
*) echo "tcp4 0 0 192.168.1.5.22 192.168.1.9.40000 $8";;
esac
END
    cat > "$d/bin/pmset" <<END
#!/bin/sh
[ "\$2" = assertions ] && { echo '   PreventUserIdleSystemSleep     1'; echo '   pid 317(caffeinate): [0x1] 00:09:26 PreventSystemSleep named: "caffeinate command-line tool"'
echo '   pid 117(powerd): [0x2] 00:09:28 PreventUserIdleSystemSleep named: "Powerd - Prevent sleep while display is on"'; echo '$9'; }
exit 0
END
    printf '#!/bin/sh\nexit 0\n' > "$d/bin/sleep"; cp "$d/bin/sleep" "$d/bin/shutdown"; cp "$d/bin/sleep" "$d/bin/sync"; cp "$d/bin/sleep" "$d/bin/ioreg"
        chmod +x "$d"/bin/*
    POWER_GUARD_PATH="$d/bin:/usr/bin:/bin" POWER_GUARD_ROUNDS=$3 POWER_GUARD_STANDBY="$d/standby" sh "$guard" > "$d/out" 2>&1
    got=$(cat "$d/slept" 2>/dev/null | wc -l)
    if [ "$((got))" = "$2" ]; then echo "ok   $1 ($2)"; else echo "FAIL $1: $((got)) standbys, expected $2"; sed 's/^/     /' "$d/out" | tail -5; fail=1; fi
    grep -qv '^hw.opd2404_sleep_test=1800$' "$d/slept" 2>/dev/null && { echo "FAIL $1: wrong request"; fail=1; }
    rm -r "$d"
}
E=ESTABLISHED L=LISTEN
sound='   pid 200(coreaudiod): [0x3] 00:00:05 PreventUserIdleSystemSleep named: "com.apple.audio.AW.context.preventuseridlesleep"'
run "not yet three minutes" 0 11 3 0 1 1000 $L '' 5000
run "three minutes"         1 12 3 0 1 1000 $L '' 5000
run "goes on every 2nd"     3 16 3 0 1 1000 $L '' 5000
run "no setting: 5 minutes" 1 20 '' 0 1 1000 $L '' 5000
run "setting 0"             0 30 0 0 1 1000 $L '' 5000
run "setting too long"      0 30 61 0 1 1000 $L '' 5000
run "one minute"            1 4 1 0 1 1000 $L '' 5000
run "on the charger"        0 30 3 1 1 1000 $L '' 5000
run "screen on"             0 30 3 0 0 1000 $L '' 5000
run "download"              0 30 3 0 1 900000 $L '' 5000
run "SSH session"           0 30 3 0 1 1000 $E '' 5000
run "sound"                 0 30 3 0 1 1000 $L "$sound" 5000
run "battery almost empty"  0 30 3 0 1 1000 $L '' 150
exit $fail
