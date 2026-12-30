// SPDX-License-Identifier: BSD-2-Clause-Patent
// When a hot battery switches the tablet off (package/PadBatteryHeat.h). Times in ms, temperatures in 0.01 C.
#include <assert.h>
#include <initializer_list>
#include <stdio.h>
#include "../package/PadBatteryHeat.h"

// Reads every `every` ms; returns the time of the power-off, or 0.
template <class T> static unsigned run(unsigned ms, unsigned every, T temp) {
    PadBatteryHeat h;
    for (unsigned t = 1000; t < ms; t += every) if (h.look(t, PadBatteryHeat::kPauseMs, temp(t))) return t;
    return 0;
}

int main() {
    auto at = [](int c) { return [c](unsigned) { return c; }; };
    for (int c : {-4000, 0, 2500, 5300, 7000, 7200, 7209}) assert(!run(3600000, 5000, at(c)));      // not above 72.0
    assert(run(3600000, 5000, at(7210)) == 1000 + 17 * 5000);       // 18 looks
    assert(run(3600000, 5000, at(7709)) == 1000 + 17 * 5000);       // 77.0 is not above 77.0
    assert(run(3600000, 5000, at(7710)) == 1000 + 5 * 5000);        // 6 looks
    // Readings every second (while charging) must not make it faster than every 5 s.
    assert(run(3600000, 1000, at(7710)) == 1000 + 5 * 5000);
    assert(run(3600000, 1000, at(7300)) == 1000 + 17 * 5000);
    // One cooler look starts the count again.
    assert(!run(3600000, 5000, [](unsigned t) { return (t / 5000) % 17 == 0 ? 7200 : 7600; }));
    assert(!run(3600000, 5000, [](unsigned t) { return (t / 5000) % 6 == 0 ? 7000 : 8500; }));
    // Falling from above 77 to between 72 and 77 keeps the longer count.
    assert(run(3600000, 5000, [](unsigned t) { return t < 20000 ? 7800 : 7400; }) == 1000 + 17 * 5000);
    puts("pad_battery_heat: OK");
}
