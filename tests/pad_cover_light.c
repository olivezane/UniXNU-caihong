// SPDX-License-Identifier: BSD-2-Clause-Patent
// Which light reports go to the keyboard over Bluetooth (package/coverd/cover_light.h).
#include <assert.h>
#include <stdio.h>
#include "../package/coverd/cover_light.h"

int main(void) {
    struct cover_light l = {0};
    uint8_t r = 0xff;
    assert(!cover_light_next(&l, true, &r));                                    // no connection yet
    cover_light_connected(&l); assert(!cover_light_next(&l, true, &r));         // connected, the report is not found yet
    cover_light_ready(&l); assert(cover_light_next(&l, true, &r) && r == 0);    // a new connection gets the state once
    assert(!cover_light_next(&l, true, &r));
    l.wanted = true; assert(cover_light_next(&l, true, &r) && r == 2);          // Caps Lock is bit 1
    assert(!cover_light_next(&l, true, &r) && l.writes == 2);
    // The connection is busy: nothing is lost, and only the last state goes out.
    l.wanted = false; assert(!cover_light_next(&l, false, &r));
    l.wanted = true; assert(!cover_light_next(&l, true, &r));
    l.wanted = false; assert(!cover_light_next(&l, false, &r)); assert(cover_light_next(&l, true, &r) && r == 0);
    // Connected again while the light is wanted: it is sent again although it did not change.
    l.wanted = true; assert(cover_light_next(&l, true, &r));
    cover_light_connected(&l); assert(!cover_light_next(&l, true, &r));
    cover_light_ready(&l); assert(cover_light_next(&l, true, &r) && r == 2);
    // The services are looked up again on the same connection: once more.
    cover_light_ready(&l); assert(cover_light_next(&l, true, &r) && r == 2);
    puts("pad_cover_light: OK");
}
