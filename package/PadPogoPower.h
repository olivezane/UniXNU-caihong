// SPDX-License-Identifier: BSD-2-Clause-Patent
// When the magnetic keyboard gets its 5 V, in the 50 ms steps of the stock driver (oplus_bsp_pogo_keyboard.ko).
//
// The keyboard restarts itself, and its Bluetooth link dies, when it has 5 V and hears nothing on the wire for 30 heartbeats of 100 ms.
// It only counts as removed after 300 ms without 5 V. (Its firmware KA026_A_1.5.7 in the stock IPeManager.apk, FUN_00407bdc and FUN_00408038
// at load address 0x403000.) 3 s of power with a pause of 0.13 s therefore made it restart over and over; the stock times never reach 30.
#pragma once
#include <stdint.h>

struct PadPogoPower {
    static constexpr unsigned kSilent = 10;     // max_disconnect_count, keyboard_core_heartbeat_hrtimer
    static constexpr unsigned kSettle = 40;     // max_plug_in_disconnect_count: at least 2 s after power on
    static constexpr unsigned kLow = 12;        // keyboard_core_poweroff_hrtimer: line low this long before power comes back
    static constexpr unsigned kHigh = 20;       // same function: line high this long, the keyboard is gone
    uint64_t step, last = 0;                    // timer ticks in 50 ms
    unsigned silent = 0, settled = 0, low = 0, high = 0;
    bool lost = false;

    explicit PadPogoPower(uint64_t hz) : step(hz / 20) {}
    void on(uint64_t now) { last = now; silent = settled = 0; }
    void off(uint64_t now) { last = now; low = high = 0; lost = true; }
    void heard() { silent = 0; }
    bool tick(uint64_t now) { if (now - last < step) return false; last = now; return true; }     // a stalled worker counts one step

    // Power is on: true when it has to go off.
    bool dead(uint64_t now) {
        if (!tick(now)) return false;
        if (silent >= kSilent && settled >= kSettle) return true;
        ++silent;
        if (settled < kSettle) ++settled;
        return false;
    }
    // Power is off, called every 10 ms: true when it may come on. A keyboard that was not lost starts after three low readings.
    bool start(uint64_t now, bool lineLow) {
        if (!lost) { low = lineLow ? low + 1 : 0; return low >= 3; }
        if (!tick(now)) return false;
        if (lineLow) { high = 0; return ++low >= kLow; }
        low = 0;
        if (++high >= kHigh) { lost = false; high = 0; }
        return false;
    }
};
