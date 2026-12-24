#!/bin/sh
# Turns on the system's own SSH server for one key of one computer. Fails closed: the server stays off unless its effective settings refuse
# passwords. To turn it off for good: sudo launchctl disable system/com.openssh.sshd, and remove org.unixnu.remote-login.plist.
PATH=${REMOTE_PATH:-/usr/bin:/bin:/usr/sbin:/sbin}; export PATH
root=${REMOTE_ROOT:-}
here=$(dirname "$0")
etc=$root/private/etc/ssh
label=system/com.openssh.sshd
date
# Earlier images left this service of theirs on the Data volume.
launchctl bootout system/org.unixnu.power-guard 2>/dev/null
rm -rf "$root/Library/LaunchDaemons/org.unixnu.power-guard.plist" "$root/Library/Application Support/UniXNU/PowerGuard"
mkdir -p "$etc/sshd_config.d"
install -o root -g wheel -m 644 "$here/sshd.conf" "$etc/sshd_config.d/010-unixnu.conf" &&
install -o root -g wheel -m 644 "$here/authorized_keys" "$etc/unixnu_authorized_keys" || { echo "cannot install the settings"; exit 1; }
ssh-keygen -A >/dev/null
settings=$(sshd -T 2>&1)
for want in 'passwordauthentication no' 'kbdinteractiveauthentication no' 'permitrootlogin no' 'allowusers unixnu' \
            'authorizedkeysfile /private/etc/ssh/unixnu_authorized_keys'; do
    printf '%s\n' "$settings" | grep -qix "$want" && continue
    echo "not started: the server would not use \"$want\""
    printf '%s\n' "$settings" | head -5
    launchctl disable $label; launchctl bootout $label 2>/dev/null
    exit 1
done
launchctl enable $label
launchctl print $label >/dev/null 2>&1 || launchctl bootstrap system /System/Library/LaunchDaemons/ssh.plist
launchctl print $label >/dev/null 2>&1 && echo "remote login is on" || { echo "the server did not load"; exit 1; }
