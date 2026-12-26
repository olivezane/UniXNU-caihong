#!/usr/bin/env bash
# pad_start_loop.sh IMAGE COUNT DIRECTORY: starts a test image COUNT times from memory; nothing on the tablet is flashed. The image must
# have opd2404-hang-watch=1 (build_ram_boot.py --add-arg), which returns to fastboot by itself after about 139 s. A start that ended early
# goes to recovery, and somebody has to bring the tablet to fastboot with the keys. The time says nothing then, so the record of every start
# is read, and a start is good when its record goes on for 90 s. Ask the owner before running this.
cd "$(dirname "$0")/.." || exit 1
image=$1 count=$2 out=$3 wait=${START_LOOP_WAIT:-900}
[ -f "$image" ] && [ "$count" -gt 0 ] 2>/dev/null && [ -n "$out" ] || { sed -n 2p "$0" | cut -c3-; exit 2; }
# build_ram_boot.py writes the arguments next to the image.
python3 -c 'import hashlib,json,sys
r = json.load(open(sys.argv[1][:-4] + ".json"))
sys.exit(r["image_sha256"] != hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest() or
         not all("opd2404-hang-watch=1" in a.split() for a in r["kernel_args"]) or not r["kernel_args"])' "$image" 2>/dev/null ||
    { echo "this image would not return to fastboot"; exit 2; }
mkdir -p "$out"; log=$out/starts.txt
say() { echo "$(date '+%F %T') $*" | tee -a "$log"; }
ready() { local s; s=$(fastboot devices 2>/dev/null | cut -f1 | head -1); [ -n "$s" ] && grep -qF "\"fastboot_serial\": \"$s\"" device.json; }
# "last record in ms, state of the power chip's watchdog": the records of this start have the same difference between their two clocks.
judge() { python3 -c 'import re,sys
parts = re.split(r"(?m)^(?=##### PADBTR01 sector)", open(sys.argv[1], errors="replace").read())[1:]
times = [re.search(r"elapsed_ms=(\d+) uptime_ms=(\d+)", p) for p in parts]
start = int(times[2][2]) - int(times[2][1])
own = [i for i, t in enumerate(times) if t and abs(int(t[2]) - int(t[1]) - start) < 60]
state = re.findall(r"hang-watch: (pmic_wdt=.*?) c4mask", "".join(parts[i] for i in own))
print(times[own[-1]][1], state[-1] if state else "")' "$1"; }
ready || { echo "the tablet is not in fastboot"; exit 1; }
say "image $(sha256sum "$image" | cut -c1-16), $count starts"
stops=0
for i in $(seq "$count"); do
    timeout 90 fastboot boot "$image" > "$out/fastboot.txt" 2>&1 || { say "start $i: fastboot failed"; exit 1; }
    begin=$SECONDS told=; sleep "${START_LOOP_PAUSE:-5}"
    until ready; do
        [ -n "$told" ] || [ $((SECONDS - begin)) -le "${START_LOOP_LATE:-165}" ] || { told=1; say "start $i: late, bring the tablet to fastboot with the keys"; }
        [ $((SECONDS - begin)) -lt "$wait" ] || { say "start $i: not back after $wait s, look at the tablet"; exit 1; }
        sleep 1
    done
    took=$((SECONDS - begin)); mkdir -p "$out/start-$i"
    python3 scripts/pad_reader.py start > "$out/start-$i/reader.txt" 2>&1 && python3 scripts/pad_reader.py trace "$out/start-$i" >> "$out/start-$i/reader.txt" 2>&1 ||
        { say "start $i: the record could not be read, stay here"; exit 1; }
    python3 scripts/pad_reader.py run 'dmesg | grep "PON log"' > "$out/start-$i/pon.txt" 2>&1
    result=$(judge "$out/start-$i/trace.txt") || { say "start $i: the record makes no sense"; exit 1; }
    if [ "${result%% *}" -ge 90000 ]; then say "start $i: good, back after $took s, record to $result"
    else stops=$((stops + 1)); say "start $i: STOPPED, record to $result"; fi
    python3 scripts/pad_reader.py fastboot >> "$out/start-$i/reader.txt" 2>&1
    end=$((SECONDS + 120)); until ready; do [ $SECONDS -lt $end ] || { say "not back in fastboot"; exit 1; }; sleep 1; done
done
say "$count starts, $stops stopped"
