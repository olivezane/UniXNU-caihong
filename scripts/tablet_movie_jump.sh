#!/bin/bash
# tablet_movie_jump.sh MOVIE: plays MOVIE (at least 7 s) with VideoToolbox as after a jump, many pictures held at once, then with three stops.
# Good: "bad 0" everywhere, and one or two lines after "let go" the footprint is back at that of the first line.
set -euo pipefail
cd "$(dirname "$0")/.."
movie=${1:?usage: tablet_movie_jump.sh MOVIE}
tar -C scripts/tablet -cf - movie_jump_check.m | bash scripts/tablet_ssh.sh 'mkdir -p /tmp/unixnu-jump; cd /tmp/unixnu-jump; tar -xf -; C=/Library/Developer/CommandLineTools
    $C/usr/bin/clang -isysroot $C/SDKs/MacOSX.sdk -O1 -fobjc-arc -w movie_jump_check.m -framework AVFoundation -framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework IOSurface -framework Foundation -o jump'
bash scripts/tablet_ssh.sh 'cat > /tmp/unixnu-jump/movie.mp4' < "$movie"
bash scripts/tablet_ssh.sh 'cd /tmp/unixnu-jump; for mode in burst pause; do echo "$mode"; ./jump movie.mp4 $mode 2>/dev/null; done; rm -rf /tmp/unixnu-jump'
