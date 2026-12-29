// SPDX-License-Identifier: BSD-2-Clause-Patent
// The periods that the audio processor holds, by their number.
//
// The number goes out as the token of the write and comes back in WRITE_DONE; the stock library reads the finished buffer from the same field
// (libar-gsl.so, 0x37acc, "Write_Done buf idx"). Periods finish in order, so a later number also ends the ones whose answer was lost.
// Counting the answers instead took one buffer out of use for each lost one, and after four the speakers stayed silent.
#pragma once
#include <stdint.h>

struct PadAudioQueue {
    static constexpr unsigned kSlots = 8;
    static constexpr unsigned kStuckMs = 1000;      // the stock library waits this long for a finished buffer (libar-gsl.so, 0x34424)
    uint64_t pending[kSlots] = {};                  // number + 1, 0 for a free slot
    uint32_t count = 0;
    uint64_t last = 0;                              // last write or answer, timer ticks

    void clear() { for (auto &p : pending) p = 0; count = 0; last = 0; }
    void sent(uint64_t number, uint64_t now)
    {
        auto &p = pending[number % kSlots];
        if (!p) ++count;
        p = number + 1;
        last = now;
    }
    // How many periods this answer ends. 0: it belongs to none that is waiting.
    unsigned finished(uint32_t token, uint64_t now)
    {
        const uint64_t upTo = pending[token % kSlots];
        if (!upTo || static_cast<uint32_t>(upTo - 1) != token) return 0;
        unsigned n = 0;
        for (auto &p : pending) if (p && p <= upTo) { p = 0; ++n; }
        count -= n;
        last = now;
        return n;
    }
    bool stuck(uint64_t now, uint64_t limit) const { return count && now > last && now - last >= limit; }
};
