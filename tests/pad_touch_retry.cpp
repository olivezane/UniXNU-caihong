// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run by tests/test_pad_touch_retry.py, which cuts the real service loop out of package/PadTouchGpio.inc into loop.inc.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include "PadOrient.h"
#include "PadTouchRetry.h"
constexpr uint64_t Ms = 24000;
constexpr int kMillisecondScale = 1, kSecondScale = 1000;
static uint64_t now = 0, limit;
struct End {};
static uint64_t mach_absolute_time() { return now; }
static void pass(uint64_t ms) { now += ms * Ms; if (now >= limit) throw End(); }
static void IOSleep(unsigned ms) { pass(ms); }
static void clock_interval_to_deadline(uint32_t n, int scale, uint64_t *t) { *t = now + uint64_t(n) * scale * Ms; }
static void clock_interval_to_absolutetime_interval(uint32_t n, int scale, uint64_t *t) { *t = uint64_t(n) * scale * Ms; }
static uint32_t OSReadBigInt32(const void *, unsigned) { return 0; }
static int padTouchIrqLock;
static bool IOSimpleLockLockDisableInterrupt(int) { return true; }
static void IOSimpleLockUnlockEnableInterrupt(int, bool) {}
static int padTouchCharger = 1;
static unsigned padTouchSuspendAcks, padTouchResumes, padTouchBusState, padTouchRecoveryDeferred, padTouchResumeErrors, padTouchIrqs, padTouchIrqHigh,
    padTouchEdges, padTouchReloadsSpared, padTouchRecovery, padTouchFaultCode, padTouchFaultState, padTouchHistory, padTouchHeartbeat, padTouchWdt,
    padTouchModeAcks, padTouchControllerState, padTouchEmptyBus, padTouchBadHeader, padTouchChecksum, padTouchBadPackets, padTouchGestureWakes, padTouchPackets, padTouchContacts;

// The chip: Good sends a report every 10 ms, Fault the watchdog packet every 10 ms, Mute nothing.
enum Chip { Good, Fault, Mute };
static const char *name;
static Chip chipState = Good;
static unsigned failLoads, brokenAfter;
static bool interrupt;
static uint64_t nextInterrupt;
struct Load { uint64_t at; bool ok, asleep; };
static std::vector<Load> loads;
static uint64_t offAt = ~0ull, onAt = ~0ull, faultAt = ~0ull;
static uint64_t offAgain = ~0ull, onAgain = ~0ull;
static bool opd2404_gop_asleep() { return (now >= offAt * Ms && now < onAt * Ms) || (now >= offAgain * Ms && now < onAgain * Ms); }
static void run()
{
    if (now >= faultAt * Ms) { faultAt = ~0ull; chipState = Fault; }
    if (opd2404_gop_asleep()) chipState = Mute;     // the chip stops with the panel
    if (chipState != Mute && now >= nextInterrupt) { interrupt = true; nextInterrupt = now + 10 * Ms; }
}
struct PadTouchWire { void *pins, *panel; bool edgeCapture = true, fastEvents = true; };
struct nvt_map {}; struct nvt_chip { nvt_map *map = nullptr; uint32_t swrst_sif = 0; bool cascade = false; };
static uint32_t readRegister(void *, unsigned at) { run(); return at == 4096 + 12 ? interrupt : 1; }
static void writeRegister(void *, unsigned at, uint32_t) { if (at == 4096 + 12) interrupt = false; }
struct Bus { void *ctx; int (*xfer)(void *, const uint8_t *, uint8_t *, size_t); };
static int transfer(void *, const uint8_t *, uint8_t *rx, size_t n)
{
    memset(rx, chipState == Fault ? 0xfd : 0, n);
    return 0;
}
static uint64_t turnAt = ~0ull;
static int opd2404_orient_angle() { return now >= turnAt * Ms ? 180 : 0; }
struct Grip { uint64_t at; uint8_t command; bool ok; };
static std::vector<Grip> grips;
static bool loseGrip;          // the chip does not answer the next grip command
static bool padTouchCommand(nvt_chip &, const uint8_t *bytes, unsigned length)
{
    const uint64_t at = now;
    pass(20);
    if (length != 2 || bytes[1] != 0x28) return chipState != Mute;
    grips.push_back({at, bytes[0], chipState != Mute && !loseGrip});
    loseGrip = false;
    return grips.back().ok;
}
static int nvt_set_page(nvt_chip *, uint32_t) { return 0; }
static int nvt_read(nvt_chip *, uint32_t at, uint8_t *to, unsigned) { if (at == 0x125860) *to = 0xa3; return 0; }
#include "grip.inc"
static int nvt_write_byte(nvt_chip *, uint32_t, uint8_t) { return 0; }
static unsigned resets;
static void padTouchResetController(PadTouchWire &) { ++resets; }
static void padTouchForward(PadTouchWire &, bool) {}
static bool padTouchLoadFirmware(nvt_chip &, uint8_t *, bool = false)
{
    const uint64_t at = now;
    const bool ok = failLoads == 0 || now >= onAgain * Ms;
    if (failLoads) --failLoads;
    loads.push_back({at, ok, opd2404_gop_asleep()});
    pass(172);
    loseGrip = ok && !strcmp(name, "lost");
    chipState = !ok ? Mute : brokenAfter ? Fault : Good;
    return ok;
}
static void padTouchWait(bool, unsigned)
{
    for (unsigned i = 0; i < 100; ++i) { run(); if (interrupt) return; pass(1); }
}
static void opd2404_digitizer_reset() {}
static void opd2404_pen_frame(const uint8_t *) {}
static uint64_t lastFrame;
static void opd2404_digitizer_frame(const uint8_t *) { lastFrame = now; }
static bool opd2404_digitizer_wake_gesture() { return false; }

static void service()
{
    PadTouchWire wire{}; nvt_chip chip; Bus bus{&wire, transfer};
    uint8_t scratch[128]{}, rx[128]{}, info[38]{}, packet[120]{};
    int appliedPower = 1; const bool routed = true;
#include "loop.inc"
}
int main(int argc, char **argv)
{
    assert(argc == 2); name = argv[1];
    auto is = [&](const char *n) { return !strcmp(name, n); };
    limit = 60000 * Ms;
    if (!is("fault") && !is("always")) { offAt = 1000; onAt = 5000; }
    else faultAt = 5000;
    if (is("wake10")) failLoads = 10;
    if (is("fault")) failLoads = 6;
    if (is("always")) brokenAfter = 1;
    if (is("off")) { failLoads = 1000; offAgain = 20000; onAgain = 40000; }     // the screen goes off while the loads fail
    if (is("turn")) turnAt = 8000;
    if (is("lost")) turnAt = 0;                           // held the other way round all the time
    if (is("turnoff")) turnAt = 2000;                     // turned while the screen is off: the wake sends it
    bool ended = false;
    try { service(); } catch (End &) { ended = true; }
    assert(ended);                                              // the loop never leaves by itself
    for (const auto &l : loads) assert(!l.asleep);
    uint64_t longest = 0;
    for (size_t i = 1; i < loads.size(); ++i) {
        const uint64_t gap = (loads[i].at - loads[i - 1].at) / Ms;
        if (!is("off")) { if (gap > longest) longest = gap; assert(gap >= 1000); }
    }
    printf("%-7s %zu loads, longest pause %llu ms, last report %llu ms\n", name, loads.size(), (unsigned long long)longest, (unsigned long long)(lastFrame / Ms));
    if (is("wake") || is("turn") || is("turnoff") || is("lost")) assert(loads.size() == 1 && loads[0].at >= 5500 * Ms && loads[0].at < 5700 * Ms);
    if (is("wake10")) assert(loads.size() == 11);
    if (is("off")) assert(loads.size() > 6 && loads.back().ok);
    if (is("fault")) assert(loads.size() == 7);
    if (is("always")) assert(loads.size() >= 20 && loads.size() <= 30 && resets == 1);     // about every 2 s, for as long as it takes
    else assert(lastFrame > limit - 200 * Ms);
    size_t good = 0;                                            // every load sends the grip zones once
    for (const auto &l : loads) good += l.ok;
    if (is("turn")) assert(grips.size() == 2 && grips[0].command == 0x7c && grips[1].ok && grips[1].command == 0x7b && grips[1].at < 8300 * Ms);
    else if (is("lost")) assert(grips.size() == 3 && !grips[1].ok && grips[2].ok && grips[2].command == 0x7b && grips[2].at < grips[1].at + 1500 * Ms);
    else assert(grips.size() == good && grips.back().command == (is("turnoff") ? 0x7b : 0x7c));
    assert(longest <= 2400);
    return 0;
}
