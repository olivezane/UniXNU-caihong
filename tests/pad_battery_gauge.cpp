// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang++ -std=c++17 -fsanitize=address,undefined -I package tests/pad_battery_gauge.cpp -o /tmp/gauge
#include "PadBattery.h"
#include <cassert>
#include <cstring>
#include <cstdio>

int main()
{
    const uint32_t wanted[] = {32778, 1, 65536, 512};
    static_assert(sizeof(wanted) == sizeof(PadBatteryGauge::request));
    assert(!memcmp(wanted, PadBatteryGauge::request, sizeof(wanted)));
    uint8_t packet[530]{};
    auto *data = packet + 1;
    auto put = [&](unsigned at, uint32_t word) { memcpy(data + at, &word, 4); };
    memcpy(data, wanted, 12);
    put(28, 4500);
    put(32, 7);
    put(36, 9230);
    put(40, 1234);
    put(44, 98);
    put(48, 55);
    put(524, 512);
    PadBatteryReading base{};
    base.valid = 1u << Voltage;
    base.value[Voltage] = 3900000;
    auto check = [&](unsigned bytes, int expected = -1) {
        auto actual = base, want = base;
        if (expected >= 0) {
            want.valid |= 1u << CycleCount;
            want.value[CycleCount] = expected;
        }
        PadBatteryGauge::Neighbours near{-7, -7, -7, -7, -7};
        assert(PadBatteryGauge::decode(data, bytes, actual, near) == (expected >= 0));
        assert(expected < 0 ? near.left == -7 && near.health == -7
                            : near.left == 4500 && near.chargerCycle == 7 && near.full == 9230 && near.cycles == expected && near.health == 98);
        assert(!memcmp(&actual, &want, sizeof(actual)));
    };
    for (unsigned i = 0; i < 528; ++i) check(i);
    check(529);
    check(528, 1234);
    for (unsigned i = 0; i < 12; ++i) {
        data[i] ^= 1;
        check(528);
        data[i] ^= 1;
    }
    put(524, 513); check(528);
    put(524, 35); check(528);
    put(524, 36); check(528, 1234);
    put(40, UINT32_MAX); check(528);
    put(40, 0); check(528, 0);
    puts("pad_battery_gauge: ok");
}
