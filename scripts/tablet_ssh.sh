#!/usr/bin/env bash
# tablet_ssh.sh [--wait SECONDS] [COMMAND]: run COMMAND on the tablet over SSH (user unixnu, this project's own key). Finds the tablet by
# the SSH servers announced on the local network; only the tablet has the key. Never uses a password.
cd "$(dirname "$0")/.." || exit 1
K=$PWD/.cache/ssh; W=0; [ "$1" = --wait ] && { W=$2; shift 2; }
O=(-i "$K/tablet" -o IdentitiesOnly=yes -o IdentityAgent=none -o BatchMode=yes -o PasswordAuthentication=no -o ConnectTimeout=5
   -o UserKnownHostsFile="$K/known_hosts" -o StrictHostKeyChecking=accept-new -o HostKeyAlias=unixnu-tablet -o ServerAliveInterval=5 -o LogLevel=ERROR
   -o ControlMaster=auto -o ControlPath="${XDG_RUNTIME_DIR:-$K}/unixnu-%C" -o ControlPersist=600)
# Before the tablet's host key is known, each candidate is tried with a scratch file: only the one that proves to be the tablet is kept.
works() {
    [ -n "$1" ] || return 1
    local h=$K/known_hosts r; [ -s "$h" ] || h=$(mktemp "$K/candidate.XXXXXX")
    r=$(ssh -o UserKnownHostsFile="$h" "${O[@]}" "unixnu@$1" 'sysctl -n hw.opd2404_smc_status >/dev/null && echo tablet' </dev/null 2>/dev/null)
    if [ "$h" != "$K/known_hosts" ]; then if [ "$r" = tablet ]; then mv "$h" "$K/known_hosts"; else rm -f "$h"; fi; fi
    [ "$r" = tablet ]
}
end=$((SECONDS + W)) at=
while :; do
    for a in $(cat "$K/address" 2>/dev/null) $(python3 -I scripts/find_ssh_hosts.py); do
        works "$a" && { at=$a; break; }
    done
    [ -n "$at" ] || [ $SECONDS -ge $end ] && break
    sleep 5
done
[ -n "$at" ] || { echo "the tablet does not answer over SSH" >&2; exit 1; }
echo "$at" > "$K/address"
exec ssh "${O[@]}" "unixnu@$at" "${@:-true}"
