#!/bin/sh
# wifi_record.sh [SECONDS]: runs on the tablet as the normal user. Keeps the Wi-Fi driver's messages (hw.opd2404_wifi_log holds the last 512) while
# networks are changed; SSH ends with the network, this goes on. Result: /tmp/unixnu-wifi-record.txt, with the tablet's clock in front.
end=$(($(date +%s) + ${1:-1800})); out=/tmp/unixnu-wifi-record.txt; last=0
echo "start $(date '+%F %T')" > "$out"
while [ "$(date +%s)" -lt "$end" ]; do
    sysctl -n hw.opd2404_wifi_log | awk -v now="$(date '+%T')" -v last="$last" 'NF && $1 + 0 > last + 0 { print now, $0 }' > "$out.part"
    if [ -s "$out.part" ]; then last=$(tail -1 "$out.part" | cut -d' ' -f2); cat "$out.part" >> "$out"; fi
    sleep 5
done
echo "end $(date '+%F %T')" >> "$out"
