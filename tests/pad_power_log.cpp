// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -I package tests/pad_power_log.cpp -o /tmp/t && /tmp/t
#include "PadPowerLog.h"
#include <assert.h>
#include <initializer_list>
#include <string.h>

static PadPowerLog log_;
static unsigned at;
static void open(uint8_t blocks, unsigned start) { memset(&log_, 0, sizeof(log_)); log_.blocks = blocks; at = start; }
static void add(uint8_t state, uint8_t event, uint16_t data)
{
    const unsigned size = (log_.blocks + 1u) * kPadPowerLogBytes;
    for (uint8_t b : {state, event, static_cast<uint8_t>(data >> 8), static_cast<uint8_t>(data)}) { log_.ring[at % size] = b; ++at; }
    log_.endBlock = static_cast<uint8_t>(at % size / kPadPowerLogBytes);
    log_.end = static_cast<uint8_t>(at % size % kPadPowerLogBytes + kPadPowerLogFirst);
}
static void start(uint16_t on) { add(1, 1, on); add(1, 2, 0x1234); add(1, 5, 0x1ff); add(1, 0xd, 0); add(1, 0xe, 0); add(3, 0xf, 0); }
static void expect(unsigned starts, const char *want)
{
    char text[1024];
    padPowerLogText(log_, starts, text, sizeof(text));
    if (strcmp(text, want)) { printf("want\n%sgot\n%s", want, text); assert(!"text"); }
}

int main()
{
    // Every place in the ring, so that records also cross from one block to the other and around the end.
    for (uint8_t blocks = 0; blocks < 2; ++blocks)
        for (unsigned first = 0; first < 234; ++first) {
            open(blocks, first);
            start(0x87);
            add(4, 6, 0x84); add(4, 7, 7); start(0x85);
            add(4, 6, 0x80); add(4, 7, 7); add(0, 0xc, 0); start(0x87);
            expect(2, "start -0: off=power-key-held type=hard on=power-key\nstart -1: off=processor type=hard on=restart\n");
        }
    open(1, 7); start(0x71c2);
    expect(6, "start -0 (incomplete): on=charger\n");
    open(1, 0); start(0x87); add(0, 9, 0x8040); add(0, 0x11, 0x0020); add(0, 0xa, 2); add(0, 0xc, 0x0020); add(0, 0x20, 1); start(0x640);
    expect(1, "start -0: fault0=voltage-too-low,too-hot fault2=voltage-too-high fault3=02 full-reset=0020(watchdog) regulator-fault on=short-power-loss\n");
    open(1, 0); start(0x87); add(4, 6, 0x83); add(4, 7, 1); start(0x1234);
    expect(1, "start -0: off=watchdog-of-the-power-chip type=warm on=1234\n");
    // Read from this tablet on 2026-12-25 after the power key was held; the stock kernel's driver shows the same events.
    const char *hex = "016201000cc00006094000060a00000604000005030078050501df050171c205010087010d0000010501df010f000101080000030e000004060084040700010"
        "70f70b207080001030e00000406008404070001070f70b207080002030e0000040600840407000705030078050501df050171c20501008705010085010d0000010501df010f"
        "70b201080000030e0000";
    open(1, 0);
    for (unsigned i = 0, value; sscanf(hex + 2 * i, "%2x", &value) == 1; ++i) reinterpret_cast<uint8_t *>(&log_)[i] = static_cast<uint8_t>(value);
    expect(6, "start -0: off=processor type=hard on=charger on=power-key on=restart\nstart -1: off=processor type=warm\nstart -2: off=processor type=warm\n"
        "start -3 (incomplete): full-reset=c000(power-was-gone) fault0=restart-pon on=charger on=power-key\n");
    open(1, 0); expect(3, "unreadable count=01 end=00:00\n");
    log_.end = kPadPowerLogFirst; expect(3, "no complete start in the log\n");
    log_.blocks = 0xff; expect(3, "unreadable count=ff end=00:4b\n");
    for (unsigned seed = 1; seed < 20000; ++seed) {             // anything in the chip and any buffer: no access outside, always an end
        unsigned x = seed * 2654435761u; auto next = [&] { x = x * 1103515245u + 12345u; return static_cast<uint8_t>(x >> 16); };
        for (auto &b : log_.ring) b = seed & 1 ? next() : next() % 0x21;
        log_.blocks = next() & 1; log_.endBlock = log_.blocks & next(); log_.end = static_cast<uint8_t>(kPadPowerLogFirst + next() % kPadPowerLogBytes);
        char *text = new char[seed % 700 + 1]; padPowerLogText(log_, 6, text, seed % 700 + 1); assert(strnlen(text, seed % 700 + 1) <= seed % 700); delete[] text;
    }
    puts("all right");
}
