// SPDX-License-Identifier: BSD-2-Clause-Patent
// The Caps Lock light against a keyboard that loses commands (package/PadPogoLight.h).
#include <assert.h>
#include <stdio.h>
#include "../package/PadPogoLight.h"

// The keyboard names its lights in every heartbeat. lose: this many commands are lost on the wire although the sender sees them go out.
struct Keyboard { bool light = false; unsigned lose = 0, got = 0; void command(bool on) { if (lose) { --lose; return; } light = on; ++got; } };

static unsigned pass(PadPogoLight &l, Keyboard &k, bool lineFree) {     // one turn of the worker, then one heartbeat
    unsigned sent = 0;
    if (l.queued) { if (lineFree) { k.command(l.wanted); ++sent; } l.sent(lineFree); }
    l.heard(k.light);
    return sent;
}

int main() {
    {   // A normal press: one command, and nothing more while the states agree.
        PadPogoLight l; Keyboard k; unsigned sent = 0;
        l.want(true); for (int i = 0; i < 50; ++i) sent += pass(l, k, true);
        assert(k.light && sent == 1);
        l.want(false); for (int i = 0; i < 50; ++i) sent += pass(l, k, true);
        assert(!k.light && sent == 2);
    }
    {   // Lost commands: before, the light stayed wrong until the next press.
        PadPogoLight l; Keyboard k; k.lose = 5;
        l.want(true); for (int i = 0; i < 6; ++i) pass(l, k, true);
        assert(k.light && !l.queued);
    }
    {   // A busy line: three tries, then the next heartbeat starts again.
        PadPogoLight l;
        l.want(true); l.sent(false); l.sent(false); assert(l.queued);
        l.sent(false); assert(!l.queued);
        assert(l.heard(false) && l.queued && l.tries == 0);
        l.sent(true); assert(!l.queued && !l.heard(true));
    }
    {   // An old heartbeat while the command waits must not count as an answer or queue twice.
        PadPogoLight l; l.want(true);
        assert(!l.heard(false) && l.queued);
        assert(!l.heard(true) && l.queued);
    }
    {   // Pressed again before the first command went out: only the last state is sent.
        PadPogoLight l; Keyboard k; l.want(true); l.want(false); pass(l, k, true);
        assert(!k.light && k.got == 1);
    }
    {   // A keyboard that is put on with its light on: macOS starts it as off.
        PadPogoLight l; Keyboard k; k.light = true;
        assert(l.heard(k.light)); pass(l, k, true);
        assert(!k.light && !l.queued);
    }
    puts("pad_pogo_light: OK");
}
