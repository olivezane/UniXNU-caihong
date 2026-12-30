#!/bin/bash
# Puts the on-screen keyboard (build_pad_touch_keyboard.py) into the owner's folder on the tablet. Needs no root and no flash. Does nothing when that
# build is there already: another build has to be allowed again in System Settings > Privacy & Security > System & App Protection Override.
set -euo pipefail
cd "$(dirname "$0")/.."
new=out/power-caihong/touch-keyboard
login=; [ "${1:-}" != --login ] || login=1
read -r hash trial < <(python3 -c "import json; r = json.load(open('$new/report.json')); print(r['cdhash'], r['trial'])")
[ "$trial" = False ] || { echo "this is a trial build" >&2; exit 1; }
{
    printf 'hash=%s login=%s\n' "$hash" "$login"
    cat <<'E'
folder="$HOME/Library/Input Methods"; app="$folder/ScreenKeyboard.app"; run="$app/Contents/MacOS/TouchKeyboard"
command="$HOME/Library/Application Support/ScreenKeyboard/login-window.command"
if codesign -dvvv "$app" 2>&1 | grep -q "^CDHash=$hash"; then
    echo "this build is there already"
    [ -z "$login" ] || open "$command"
    exit 0
fi
# The new build may not type before the owner has allowed it, and that cannot be done on the lock screen.
if ioreg -n Root -d1 | grep -q '"IOConsoleLocked" = Yes'; then echo "the tablet is locked: unlock it first" >&2; exit 1; fi
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
base64 -D <<'Q' | tar -C "$work" -xf -
E
    tar -cf - -C "$PWD/$new" ScreenKeyboard.app -C "$PWD/package/touch-keyboard" login-window.sh | base64 -w0; echo; echo Q
    cat <<'E'
codesign -v "$work/ScreenKeyboard.app"
pkill -x -u "$(id -u)" TouchKeyboard || true; sleep 0.5
mkdir -p "$folder"; rm -rf "$app"; mv "$work/ScreenKeyboard.app" "$app"
"$run" --select || "$run" --on
# At every login, for a tablet that was restarted while it was locked: macOS itself starts an input method only when a program wants to write.
agent="$HOME/Library/LaunchAgents/org.unixnu.screenkeyboard.plist"
mkdir -p "$HOME/Library/LaunchAgents"
plutil -create xml1 "$agent"
plutil -insert Label -string org.unixnu.screenkeyboard "$agent"
plutil -insert RunAtLoad -bool true "$agent"
plutil -insert ProgramArguments -json "[\"/usr/bin/open\", \"-g\", \"$app\"]" "$agent"
plutil -lint "$agent"
# For the login window an administrator has to put it into a system folder: with --login this asks for the password in Terminal on the tablet.
keep="$HOME/Library/Application Support/ScreenKeyboard"
rm -rf "$keep"; mkdir -p "$keep"; mv "$work/login-window.sh" "$keep/"
printf '#!/bin/sh\nclear\necho "屏幕键盘：放进登录窗口，需要你的登录密码（输入时不显示）"\nsudo sh "%s/login-window.sh" "%s"\n' "$keep" "$app" > "$keep/login-window.command"
chmod +x "$keep/login-window.command"
open -g "$app"; sleep 2; "$run" --toggle
pgrep -x -u "$(id -u)" TouchKeyboard > /dev/null && echo "installed and started; now allow it"
[ -z "$login" ] || open "$command"
E
} | scripts/tablet_ssh.sh --wait 10 'bash -s'
