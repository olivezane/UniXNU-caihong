#!/usr/bin/env bash
# tablet_heap_check.sh SUBMITS "ENV..."...: compile scripts/tablet/heap_check.m on the tablet and run it once per argument with those settings.
set -euo pipefail
cd "$(dirname "$0")/.."
n=$1; shift
scripts/tablet_ssh.sh 'cat > /tmp/heap_check.m' < scripts/tablet/heap_check.m
{ echo 'C=/Library/Developer/CommandLineTools; $C/usr/bin/clang -isysroot $C/SDKs/MacOSX.sdk -O1 -fobjc-arc /tmp/heap_check.m -framework Foundation -framework Metal -framework IOKit -o /tmp/heap_check || exit 1'
  for e in "$@"; do echo "echo '== $e'; env $e /tmp/heap_check $n 2>/tmp/hc.err; grep -v NM- /tmp/hc.err | head -3"; done; } | scripts/tablet_ssh.sh 'bash -s'
