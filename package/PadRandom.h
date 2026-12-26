// SPDX-License-Identifier: BSD-2-Clause-Patent
// The chip's random number generator (qrng@10c3000 of the stock device tree: no set-up, no clock). Only read, as Linux's qcom-rng does for
// "qcom,trng": a word may be taken from +0 once bit 0 of +4 is set. Test: tests/pad_random.cpp.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum PadRandomResult { PadRandomGood, PadRandomNoAnswer, PadRandomStuck };

// read(offset) gives a register, wait() passes about 10 us. A word that is empty, full or the one before says the generator does not work.
template <typename Read, typename Wait>
static inline PadRandomResult padRandomFill(uint32_t *out, size_t words, Read read, Wait wait)
{
    uint32_t last = 0;
    for (size_t i = 0; i < words; ++i) {
        unsigned waited = 0;
        while (!(read(4) & 1u)) {
            if (++waited > 1000) return PadRandomNoAnswer;
            wait();
        }
        const uint32_t word = read(0);
        if (!word || word == ~0u || (i && word == last)) return PadRandomStuck;
        out[i] = last = word;
    }
    return PadRandomGood;
}
