// SPDX-License-Identifier: BSD-2-Clause-Patent
// Which channel of the SPMI arbiter (version 7) a peripheral has, and whether it is ours. Several channels can name the same peripheral.
// Only the owner may write: the stock driver looks before every write and refuses otherwise (spmi-pmic-arb.ko pmic_arb_offset_v7,
// "disallowed SPMI write"). Our processor is execution environment 0 (live.dts, qcom,spmi@c42d000, qcom,ee).
#pragma once
#include <stdint.h>

struct PadSpmiChannel {
    int apid;    // -1: the peripheral has none
    bool ours;
};

// map[i]: the channel's peripheral (core + 0x2000), slave and address in bits 8 to 19. owner[i]: its owner (cnfg), bits 0 to 2.
inline PadSpmiChannel padSpmiChannel(const volatile uint32_t *map, const volatile uint32_t *owner, uint32_t count, uint32_t peripheral)
{
    PadSpmiChannel found = {-1, false};
    for (uint32_t i = 0; i < count; ++i) {
        if (((map[i] >> 8) & 0xfffu) != peripheral) continue;
        const bool ours = (owner[i] & 7u) == 0u;
        if (found.apid < 0 || ours) found = {static_cast<int>(i), ours};
    }
    return found;
}
