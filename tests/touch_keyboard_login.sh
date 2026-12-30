#!/bin/sh
# package/touch-keyboard/login-window.sh in a folder of its own.
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
check() { [ "$2" = "$3" ] && echo "ok    $1" || { echo "FAIL  $1: expected '$2', got '$3'"; touch "$T/failed"; }; }
mkdir -p "$T/from/ScreenKeyboard.app/Contents/MacOS" "$T/root/Library/LaunchAgents"
cp package/touch-keyboard/login-window.sh "$T/from/"; echo one > "$T/from/ScreenKeyboard.app/Contents/MacOS/TouchKeyboard"; echo x > "$T/root/Library/LaunchAgents/other.plist"
chmod -R go+w "$T/from/ScreenKeyboard.app"
run() { KEYS_ROOT="$T/root" sh "$T/from/login-window.sh" "${@:-$T/from/ScreenKeyboard.app}"; }
app="$T/root/Library/Application Support/ScreenKeyboard/ScreenKeyboard.app/Contents/MacOS/TouchKeyboard"; agent="$T/root/Library/LaunchAgents/org.unixnu.screenkeyboard.login.plist"
run > /dev/null; check "copies the program" one "$(cat "$app")"
check "nobody else may change it" "" "$(find "$T/root/Library/Application Support" -perm /022)"
check "only in the login window" "LoginWindow --login" "$(python3 -c "import plistlib,sys; p = plistlib.load(open(sys.argv[1], 'rb')); assert p['RunAtLoad'] is True and p['ProgramArguments'][0].startswith('/Library/'); print(p['LimitLoadToSessionType'], p['ProgramArguments'][1])" "$agent")"
echo two > "$T/from/ScreenKeyboard.app/Contents/MacOS/TouchKeyboard"; run > /dev/null; check "a new build replaces it" two "$(cat "$app")"
run "$T/none" 2> /dev/null; check "a wrong path changes nothing" two "$(cat "$app")"
run --remove > /dev/null; check "and takes it away again, only that" "other.plist" "$(ls "$T/root/Library/LaunchAgents" "$T/root/Library/Application Support" | grep -v : | grep .)"
[ "$(id -u)" = 0 ] || { sh "$T/from/login-window.sh" "$T/from/ScreenKeyboard.app" 2> /dev/null; check "not without sudo" 1 $?; }
[ ! -e "$T/failed" ] || exit 1
echo "all right"
