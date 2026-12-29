// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -I package tests/pad_shell_temp.cpp -o /tmp/t && /tmp/t
#include "PadShellTemp.h"
#include <assert.h>
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int main()
{
    // Table and conversion: 100 kOhm at half scale is 25.6 degrees; hotter gives a lower code, without a step back.
    static_assert(kPadThermCount == 114);
    for (unsigned i = 1; i < kPadThermCount; ++i) assert(kPadThermOhm[i] < kPadThermOhm[i - 1]);
    assert(padThermMc(0x2000) == 25600);
    int32_t last = INT32_MAX; unsigned good = 0;
    for (uint32_t code = 0; code <= 0xffff; ++code) {
        const int32_t mc = padThermMc(uint16_t(code));
        if (mc == kPadShellNone) continue;
        assert(code < 0x4000 && mc <= last && mc >= -10240 && mc <= 105472);
        if (last != INT32_MAX) assert(last - mc < 400);
        last = mc; ++good;
    }
    assert(good > 10000);
    for (uint16_t code : {0x0000, 0x4000, 0x8000, 0xffff, 0x3fff, 0x0001}) assert(padThermMc(code) == kPadShellNone);

    // The fit against the numbers of the configuration file in floating point.
    const double factor[3][6] = {{0.003297, 0.593698, 1.167185, -0.476494, -0.083724, -0.244409},
                                 {0.268382, 0.275746, 1.582154, -0.441280, -0.290072, -0.405652},
                                 {0.425358, 0.091635, 2.012076, -0.385023, -0.370734, -0.769330}};
    const double offset[3] = {-103.26567409, -934.01941174, -1322.40560956};
    srand(1);
    for (unsigned n = 0; n < 100000; ++n) {
        int32_t mc[6]; for (auto &m : mc) m = rand() % 115000 - 10000;
        for (unsigned f = 0; f < 3; ++f) {
            double want = offset[f]; for (unsigned i = 0; i < 6; ++i) want += factor[f][i] * mc[i];
            assert(fabs(padShellFitMc(f, mc) - want) < 3);
        }
    }
    int32_t even[6] = {35000, 35000, 35000, 35000, 35000, 35000};
    for (unsigned f = 0; f < 3; ++f) { const int32_t mc = padShellFitMc(f, even); assert(mc > 30000 && mc < 36000); }
    even[3] = kPadShellNone; assert(padShellFitMc(1, even) == kPadShellNone);

    // Smoothing: slow changes pass, fast ones are averaged, a jump over 20 degrees counts only the second time.
    PadShellFace f;
    assert(padShellSmooth(f, 30000, 5) == 30000 && padShellSmooth(f, 32000, 5) == 32000);
    assert(padShellSmooth(f, 37000, 5) == 33000);
    assert(padShellSmooth(f, 60000, 5) == 33000 && padShellSmooth(f, 60000, 5) > 33000);
    f = {}; padShellSmooth(f, 30000, 5); assert(padShellSmooth(f, 45000, 3600) == 45000);

    // Levels: up at the first list, down two degrees lower (one at 40 and 41).
    auto gear = [](int place) { return place < 1 ? -1 : place - 1; };
    int p = padGearPlace(-1, 20000); assert(p == -1 && padGearCpuLevel(p) == -1);
    p = padGearPlace(-1, 25000); assert(p == 0 && padGearCpuLevel(p) == -1);
    p = padGearPlace(p, 32999); assert(gear(p) == 2 && padGearCpuLevel(p) == -1);
    p = padGearPlace(p, 33000); assert(gear(p) == 3 && padGearCpuLevel(p) == 0);
    p = padGearPlace(p, 31000); assert(gear(p) == 3);
    p = padGearPlace(p, 30999); assert(gear(p) == 2);
    const struct { int degrees, gear, level; } up[] = {{35,4,0},{37,5,2},{39,6,2},{40,7,2},{41,8,3},{43,9,5},{45,10,6},{47,11,7},{49,12,9},{51,13,11},{63,19,11},{90,19,11}};
    for (auto &u : up) { p = padGearPlace(-1, u.degrees * 1000); assert(gear(p) == u.gear && padGearCpuLevel(p) == u.level); }
    p = padGearPlace(padGearPlace(-1, 41000), 40000); assert(gear(p) == 8);
    p = padGearPlace(p, 39999); assert(gear(p) == 7);
    p = padGearPlace(padGearPlace(-1, 60000), 20000); assert(p == -1);
    for (int from = -1; from < kPadGears; ++from)
        for (int32_t mc = 0; mc < 90000; mc += 250) { const int q = padGearPlace(from, mc); assert(q >= -1 && q < kPadGears && padGearPlace(q, mc) == q); }

    // Limits.
    assert(!padCpuLevelKHz(-1, 2) && !padCpuLevelKHz(12, 2) && !padCpuLevelKHz(0, 4));
    assert(padCpuLevelKHz(0, 2) == 2496000 && !padCpuLevelKHz(0, 0) && !padCpuLevelKHz(0, 1) && !padCpuLevelKHz(0, 3));
    assert(padLowerCap(0, 5) == 5 && padLowerCap(5, 0) == 5 && padLowerCap(5, 4) == 4 && !padLowerCap(0, 0));
    for (int m = -1; m < 12; ++m) assert(padCpuLevelKHz(m, 1) == padCpuLevelKHz(m, 3));
    // Hotter never means a higher limit on the way the levels are really used.
    for (unsigned d = 0; d < 4; ++d) {
        uint32_t before = UINT32_MAX;
        for (int q = -1; q < kPadGears; ++q) { const uint32_t c = padCpuLevelKHz(padGearCpuLevel(q), d); if (c) { assert(c <= before); before = c; } else assert(before == UINT32_MAX); }
    }
    // GPU and brightness, by tempGear (place - 1).
    for (int g = -1; g < 20; ++g) assert(padGearGpuMHz(g + 1) == (g < 11 ? 0u : g < 14 ? 500u : 366u));
    const struct { int degrees; uint32_t nits; } light[] = {{20,0},{35,0},{37,1100},{40,800},{41,600},{43,450},{45,350},{47,250},{49,100},{90,100}};
    for (auto &l : light) assert(padGearNits(padGearPlace(-1, l.degrees * 1000)) == l.nits);
    assert(!padGearNits(-1) && !padGearNits(21));
    const struct { uint32_t blLevel, realMilliNits; } curve[] = {{0,0},{2,2000},{100,100000},{200,400000}};
    assert(padLevelForMilliNits(curve, 0) == 0 && padLevelForMilliNits(curve, 2000) == 2 && padLevelForMilliNits(curve, 250000) == 150);
    assert(padLevelForMilliNits(curve, 249999) == 149 && padLevelForMilliNits(curve, 400000) == 200 && padLevelForMilliNits(curve, 9000000) == 200);
    puts("all right");
}
