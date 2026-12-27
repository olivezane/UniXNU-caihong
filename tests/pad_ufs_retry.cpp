// SPDX-License-Identifier: BSD-2-Clause-Patent
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package tests/pad_ufs_retry.cpp -o /tmp/t && /tmp/t
#include "PadUfsRetry.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <cstring>
using namespace PadUfsRetry;

struct Response {
    uint8_t b[34 + 18]{};
    Response(uint8_t format, uint8_t key, unsigned length = 18, int segment = -1)
    {
        const unsigned s = segment < 0 ? length + 2 : unsigned(segment);
        b[10] = uint8_t(s >> 8); b[11] = uint8_t(s);
        b[32] = uint8_t(length >> 8); b[33] = uint8_t(length);
        b[34] = format;
        b[(format & 0x7f) >= 0x72 ? 35 : 36] = key;
    }
};
static bool sentAgain(uint32_t status, const Response &r) { return again(withSense(status, r.b)); }

int main()
{
    // UNIT ATTENTION in both forms, with the "valid" and "filemark" bits set as well.
    for (uint8_t format : {0x70, 0xf0, 0x72}) {
        assert(sentAgain(0x02, Response(format, 6)));
        assert(sentAgain(0x02, Response(format, 0xa6)));
        for (uint8_t key = 0; key < 16; ++key) assert(sentAgain(0x02, Response(format, key)) == (key == 6));   // a medium error stays one
    }
    // An error of an earlier command, no sense, sense that is cut or claims more than there is.
    for (uint8_t format : {0x00, 0x71, 0x73, 0x7f}) assert(!sentAgain(0x02, Response(format, 6)));
    assert(!sentAgain(0x02, Response(0x70, 6, 0)) && !sentAgain(0x02, Response(0x70, 6, 2)) && sentAgain(0x02, Response(0x70, 6, 3)));
    assert(!sentAgain(0x02, Response(0x72, 6, 1)) && !sentAgain(0x02, Response(0x70, 6, 18, 0)) && !sentAgain(0x02, Response(0x70, 6, 18, 19)));
    // Only with CHECK CONDITION, and not with a response code beside it. Everything else is as before.
    const Response attentionSense(0x70, 6);
    for (uint32_t status : {0x00u, 0x102u, 0x18u, 0xffffu}) assert(withSense(status, attentionSense.b) == status && !again(status));
    assert(again(Lost) && !pauseUs(Lost, 9));
    assert(sentAgain(0x08, attentionSense) && sentAgain(0x28, attentionSense) && !again(0x02));
    // DirectUfsData.inc tells an UNMAP the device does not know by the low byte.
    assert((withSense(0x02, Response(0x70, 5).b) & 0xff) == 0x02 && withSense(0x02, Response(0x70, 5).b) != 0);
    // At once after an attention; a busy device gets the pauses it had.
    const uint32_t attended = withSense(0x02, attentionSense.b);
    const unsigned pauses[] = {50, 100, 200, 400, 1000, 1000};
    for (unsigned i = 0; i < 6; ++i) assert(pauseUs(0x08, i) == pauses[i] && pauseUs(0x28, i) == pauses[i] && !pauseUs(attended, i));
    {   // Whether writes may be gone from the cache of the chip.
        const auto gone = [](uint8_t format, uint8_t key, uint8_t code, unsigned length = 18, uint8_t lun = 0) {
            Response r(format, key, length); r.b[0] = 0x21; r.b[2] = lun; r.b[7] = 2;
            r.b[(format & 0x7f) >= 0x72 ? 36 : 46] = code;
            return cacheGone(r.b);
        };
        for (uint8_t format : {0x70, 0xf0, 0x72}) {
            assert(gone(format, 6, 0x29) && !gone(format, 6, 0x2a) && !gone(format, 6, 0x3f) && !gone(format, 3, 0x11) && !gone(format, 5, 0x20));
            assert(!gone(format, 6, 0x29, 18, 0xd0));      // another logical unit
        }
        assert(gone(0x71, 3, 0x0c) && gone(0x73, 3, 0x0c) && gone(0x70, 0, 0, 0) && gone(0x70, 6, 0x2a, 8));
        Response good(0x70, 6); good.b[0] = 0x21; good.b[46] = 0x29; assert(!cacheGone(good.b));    // GOOD: what is behind it means nothing
    }
    puts("ufs retry ok");
}
