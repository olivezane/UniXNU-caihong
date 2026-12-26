// SPDX-License-Identifier: BSD-2-Clause-Patent
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package tests/pad_battery_times.cpp -o /tmp/t && /tmp/t
#include "PadBattery.h"
#include <cassert>
#include <climits>
#include <cstdio>
#include <initializer_list>

constexpr int32_t None = PadBatteryTimes::Unknown;
constexpr uint32_t All = 0xff | 1u << Full;
struct Battery {
    int32_t v[FieldCount]{};
    PadBatteryTimes times;
    // The readings of this tablet on 2026-12-26: 51.89 %, 4925398 uAh of 9492 mAh.
    Battery() { v[Present] = 1; v[Status] = 2; v[Capacity] = 5189; v[Charge] = 4925398; v[Full] = 9492000; }
    void expect(int32_t remaining, int32_t toEmpty, int32_t toFull, bool warn = false, uint32_t valid = All)
    {
        const auto e = times.update(v, valid);
        if (e.remaining != remaining || e.toEmpty != toEmpty || e.toFull != toFull || e.warn != warn) {
            printf("got %d %d %d %d, want %d %d %d %d\n", e.remaining, e.toEmpty, e.toFull, e.warn, remaining, toEmpty, toFull, warn);
            assert(false);
        }
    }
};

int main()
{
    {
        Battery b;
        b.v[Current] = 1000000;             // 4925 mAh at 1 A
        b.expect(296, 296, None);
        b.v[Current] = 2000000;             // a jump counts for a quarter: 1.25 A
        b.expect(236, 236, None);
        for (int i = 0; i < 60; ++i) b.times.update(b.v, All);
        b.expect(148, 148, None);
        b.v[Current] = 0;                   // no current, no estimate; and no old average afterwards
        b.expect(None, None, None);
        b.v[Current] = 1000000;
        b.expect(296, 296, None);
        b.v[Current] = 1;                   // next to nothing for long: the most powerd shows
        for (int i = 0; i < 200; ++i) b.times.update(b.v, All);
        b.expect(1200, 1200, None);
    }
    {
        Battery b;                          // plugged in: the average starts again, both ways
        b.v[Current] = 1000000;
        b.expect(296, 296, None);
        b.v[Online] = 1; b.v[Status] = 1; b.v[Current] = -3000000;   // 4566.6 mAh missing
        b.expect(91, None, 91);
        b.expect(None, None, None, false, 0xff);                      // full charge unknown
        b.v[Current] = 500000;              // the adapter gives less than the tablet uses: not charging (PadBattery.cpp)
        b.expect(None, None, None);
        b.v[Status] = 4; b.v[Current] = 0;
        b.expect(0, None, 0);
        b.v[Online] = 0; b.v[Status] = 2; b.v[Current] = 1000000;
        b.expect(296, 296, None);
    }
    {
        Battery b;                          // charging with nothing missing: no estimate, no division by nothing
        b.v[Online] = 1; b.v[Status] = 1; b.v[Current] = -100000; b.v[Charge] = b.v[Full];
        b.expect(None, None, None);
    }
    {
        Battery b;
        b.v[Current] = 1000000;
        b.v[Capacity] = 1050; b.expect(296, 296, None, false);        // 11 % as shown
        b.v[Capacity] = 1049; b.expect(296, 296, None, true);
        b.v[Capacity] = 0; b.v[Charge] = 1; b.expect(1, 1, None, true);
        b.v[Charge] = 0; b.expect(0, 0, None, true);
        b.v[Online] = 1; b.expect(None, None, None, false);
        b.v[Online] = 0; b.v[Present] = 0; b.expect(None, None, None, false);
    }
    for (int32_t current : {INT32_MIN, INT32_MIN + 1, -1, 1, INT32_MAX})
        for (int32_t status : {1, 2, 3, 4})
            for (int32_t online : {0, 1}) {
                Battery b;
                b.v[Charge] = INT32_MAX; b.v[Full] = INT32_MAX; b.v[Current] = current; b.v[Status] = status; b.v[Online] = online;
                for (int i = 0; i < 8; ++i) {
                    const auto e = b.times.update(b.v, All);
                    for (int32_t m : {e.remaining, e.toEmpty, e.toFull}) assert(m == None || (m >= 0 && m <= 1200));
                }
            }
    puts("battery times ok");
}
