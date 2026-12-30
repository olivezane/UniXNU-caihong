// SPDX-License-Identifier: BSD-2-Clause-Patent
// When a hot battery switches the tablet off, as in the stock driver: oplus_comm_tbatt_power_off_kthread (oplus_chg_v2.ko 0x23cbc).
// It looks every 5 s (1250 jiffies). Above poweroff_emergency_batt_temp six times in a row, or above poweroff_high_batt_temp eighteen
// times in a row, it calls kernel_power_off. One look that is not above starts the count again.
#pragma once
#include <stdint.h>

struct PadBatteryHeat {
    static constexpr int32_t kHigh = 720;       // live.dts oplus_spec,poweroff_high_batt_temp = 0x2d0, in 0.1 C
    static constexpr int32_t kEmergency = 770;  // live.dts oplus_spec,poweroff_emergency_batt_temp = 0x302
    static constexpr unsigned kHighLooks = 18, kEmergencyLooks = 6, kPauseMs = 5000;
    uint64_t next = 0;
    unsigned high = 0, emergency = 0;

    // A reading in 0.01 C. pause: 5 s in the unit of now. True when the tablet has to go off. The battery is also read more often than
    // every 5 s while charging: those readings do not count.
    bool look(uint64_t now, uint64_t pause, int32_t centi) {
        if (now < next) return false;
        next = now + pause;
        const int32_t t = centi / 10;
        emergency = t > kEmergency ? emergency + 1 : 0;
        high = t > kHigh ? high + 1 : 0;
        return high >= kHighLooks || emergency >= kEmergencyLooks;
    }
};
