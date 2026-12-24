// SPDX-License-Identifier: BSD-2-Clause-Patent
// The official keyboard's Bluetooth address as one number, for the keyboard driver (PadPogoHid.inc) and the Bluetooth driver.
#pragma once
#include <stdint.h>

extern "C" uint64_t opd2404_cover_address __attribute__((weak_import));     // KernelSupport.c; 0 until the keyboard was seen

namespace pad_cover {
constexpr uint64_t kKnown = 1ull << 48;
inline uint64_t addressKey(const uint8_t *le) {
    uint64_t key = kKnown;
    for (unsigned i = 0; i < 6; ++i) key |= uint64_t(le[i]) << (8 * i);
    return key;
}
inline uint64_t addressKey(const char *text) {        // aa:bb:cc:dd:ee:ff, 0 when it is not one
    uint64_t key = 0;
    for (unsigned i = 0; i < 17; ++i) {
        const char c = text[i];
        if (i % 3 == 2) { if (c != ':') return 0; continue; }
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return 0;
        key = key << 4 | unsigned(digit);
    }
    return text[17] ? 0 : key | kKnown;
}
} // namespace pad_cover
