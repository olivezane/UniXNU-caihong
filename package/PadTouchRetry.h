// SPDX-License-Identifier: BSD-2-Clause-Patent
// When the touch controller gets its firmware again.
//
// The stock driver never gives up: nvt_esd_handle (oplus_bsp_tp_nt36532_noflash.ko) calls nvt_reset, which loads the firmware, whenever
// more than 2000 ms passed without an interrupt, and esd_handle_func (oplus_bsp_tp_common.ko) always queues itself again. live.dts has
// esd_handle_support. A load that failed leaves a chip that sends no interrupts, so the clock has to start the next one.
#pragma once
#include <stdint.h>

struct PadTouchRetry {
    static constexpr unsigned kWakeMs = 500, kFirstMs = 1000, kRepeatMs = 2000;
    uint64_t perMs, next = 0;       // timer ticks
    unsigned failures = 0;          // loads since the last good packet
    bool pending = false;           // the chip has no usable firmware

    explicit PadTouchRetry(uint64_t ticksPerMs) : perMs(ticksPerMs) {}
    void asleep() { failures = 0; pending = false; }
    void awake(uint64_t now) { failures = 0; pending = true; next = now + kWakeMs * perMs; }
    bool due(uint64_t now) const { return now >= next; }
    void count(uint64_t now) { if (failures < 1000) ++failures; pause(now); }
    void failed(uint64_t now) { pending = true; pause(now); }       // counted before
    void loaded() { failures = 0; next = 0; pending = false; }
    void goodPacket() { failures = 0; next = 0; }

private:
    void pause(uint64_t now) { next = now + (failures > 1 ? kRepeatMs : kFirstMs) * perMs; }
};
