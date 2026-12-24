#!/bin/sh
# Once, silently: makes en0 a Wi-Fi service. Starts without the Wi-Fi driver stored it as an Ethernet adapter, which hides it from the
# Wi-Fi menu (as in unixnu-coverd's fix_wifi_service).
PATH=${WIFI_SETUP_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
marker=${WIFI_SETUP_ROOT:-}/private/var/db/org.unixnu.wifi-check.done1   # the name the earlier Wi-Fi test used
[ -e "$marker" ] && exit 0
date
tries=0
until networksetup -listallhardwareports | grep -q 'Device: en0'; do
    tries=$((tries + 1)); [ $tries -lt 60 ] || { echo "no en0"; exit 1; }
    sleep 3
done
services() { networksetup -listallnetworkservices; }
services | grep -qx 'Wi-Fi' || networksetup -createnetworkservice 'Wi-Fi' 'Wi-Fi' || networksetup -createnetworkservice 'Wi-Fi' en0
networksetup -setdhcp 'Wi-Fi'
services | grep -qx 'Ethernet Adapter (en0)' && networksetup -removenetworkservice 'Ethernet Adapter (en0)'
networksetup -setnetworkserviceenabled 'Wi-Fi' on
services | grep -qx 'Wi-Fi' && touch "$marker"
