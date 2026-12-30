#!/bin/sh
# Puts the on-screen keyboard into the login window, where programs of the user do not run: sudo sh login-window.sh APP | --remove
# The copy belongs to root, because it runs as root there. It is the same program, so the owner's permission to type holds for it as well.
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
folder=${KEYS_ROOT:-}/Library/Application\ Support/ScreenKeyboard
agent=${KEYS_ROOT:-}/Library/LaunchAgents/org.unixnu.screenkeyboard.login.plist
[ -n "${KEYS_ROOT:-}" ] || [ "$(id -u)" = 0 ] || { echo "run it with sudo" >&2; exit 1; }
[ "$1" = --remove ] || [ -d "$1" ] || { echo "no such app: $1" >&2; exit 1; }
rm -rf "$agent" "$folder"
[ "$1" != --remove ] || { echo "removed from the login window"; exit 0; }
mkdir -p "$folder" "$(dirname "$agent")" && cp -R "$1" "$folder/ScreenKeyboard.app" || exit 1
[ -n "${KEYS_ROOT:-}" ] || chown -R root:wheel "$folder"
chmod -R u=rwX,go=rX "$folder"
[ -n "${KEYS_ROOT:-}" ] || codesign -v "$folder/ScreenKeyboard.app" || { rm -rf "$folder"; exit 1; }
cat > "$agent" <<E
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>org.unixnu.screenkeyboard.login</string>
<key>LimitLoadToSessionType</key><string>LoginWindow</string>
<key>RunAtLoad</key><true/>
<key>ProgramArguments</key><array><string>/Library/Application Support/ScreenKeyboard/ScreenKeyboard.app/Contents/MacOS/TouchKeyboard</string><string>--login</string></array>
</dict></plist>
E
chmod 644 "$agent"
echo "done: the keyboard is in the login window from the next start on"
