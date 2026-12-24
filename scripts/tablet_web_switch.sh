#!/usr/bin/env bash
# tablet_web_switch.sh OUT_DIR "SETTING=1 ..."...: show scripts/tablet/web_layers.html once per argument, with those driver settings given to WebKit's
# drawing process, and say which rows are drawn wrong. The first run is without settings. Run tablet_web_probe.sh once before (it compiles the program).
set -euo pipefail
cd "$(dirname "$0")/.."
out=$1; shift; mkdir -p "$out"; rm -f "$out"/s[0-9]*
{ echo 'cd /tmp/webp; rm -rf sw; mkdir sw'
  i=0; for e in "" "$@"; do
    a=; for v in $e; do a+=" --env __XPC_$v"; done
    echo "open -n -W$a P.app --args /tmp/webp/web_layers.html /tmp/webp/sw/s$i 3.6 /tmp/webp/s.js 2>/dev/null & sleep 2.5; p=\$(pgrep -n com.apple.WebKit.GPU); echo \"s$i env seen: \$(ps eww -p \$p | grep -o 'NATIVE_METAL[A-Z0-9_]*=[^ ]*' | tr '\n' ' ')\"; wait"
    i=$((i + 1)); done; } | scripts/tablet_ssh.sh 'bash -s'
scripts/tablet_ssh.sh 'cd /tmp/webp/sw && tar -czf - *' 2>/dev/null | tar --warning=no-unknown-keyword -C "$out" -xzf -
i=0; for e in "" "$@"; do echo "== ${e:-no settings}"; python3 scripts/show_web_layers.py "$out/s$i" --short; i=$((i + 1)); done
