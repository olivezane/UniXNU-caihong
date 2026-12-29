// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run by tests/test_pad_backlight.py, which cuts the real writes, fades and limit of package/PadBacklightService.cpp into service.inc.
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
constexpr uint64_t NSEC_PER_MSEC = 1000000;
static uint64_t now;        // ms
static uint64_t nowAbs() { return now * NSEC_PER_MSEC; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *out) { *out = ns; }
struct OSObject {};
struct IOTimerEventSource {
    uint64_t at = 0;
    void setTimeoutMS(unsigned ms) { at = now + ms; }
    void cancelTimeout() { at = 0; }
    bool due() { if (!at || now < at) return false; at = 0; return true; }
};
static int32_t opd2404_backlight_service_stats[8];
static uint32_t gCapGoal = 2047, light;
static uint64_t busyUntil;
static int writes;
static int opd2404_backlight_set_level(uint32_t l) { ++writes; if (now < busyUntil) return -121; light = l; return 0; }
#include "numbers.inc"
struct PadBacklightService : OSObject {
    IOTimerEventSource retry, fade, limit, *retryTimer = &retry, *fadeTimer = &fade;
    uint32_t tries = 0, level = 0, cap = 2047, from = 0, to = 0;
    bool failed = false;
    uint64_t startTime = 0, period = 0;
#include "service.inc"
    void wait(unsigned ms) {
        for (; ms; --ms) {
            ++now;
            if (retry.due()) retryStep(this, &retry);
            if (fade.due()) fadeStep(this, &fade);
            if (limit.due()) capStep(this, &limit);
        }
    }
};
int main() {
    PadBacklightService s;
    now = 1000;
    s.beginFade(1000, 0); assert(light == 1000 && writes == 1); s.wait(1000); assert(writes == 1);
    busyUntil = now + 90; s.beginFade(900, 0); s.wait(1000); assert(light == 900 && writes == 4);      // the second try reaches the chip
    busyUntil = now + 60000; writes = 0; s.beginFade(800, 0); s.wait(5000); assert(writes == 4 && light == 900);  // gives up
    busyUntil = 0; s.beginFade(1000, 0); s.wait(1000); assert(light == 1000);
    // The bus is busy for longer than the whole fade: its last step still arrives.
    busyUntil = now + 300; s.beginFade(200, 250); s.wait(1000); assert(light == 200 && s.level == 200);
    s.beginFade(1000, 0);
    busyUntil = now + 120; s.beginFade(200, 250); s.wait(1000); assert(light == 200);                   // busy at its beginning only
    // The same with the limit for a hot tablet, and a second request while the first is tried again.
    s.beginFade(2000, 0); busyUntil = now + 400; gCapGoal = 1500; s.limit.setTimeoutMS(1); s.wait(2000);
    assert(light == 1500 && s.level == 2000);
    busyUntil = now + 40; s.beginFade(400, 0); s.wait(10); s.beginFade(500, 0); s.wait(1000); assert(light == 500);
    busyUntil = now + 40; s.beginFade(600, 0); s.wait(10); s.beginFade(600, 0); s.wait(1000); assert(light == 600);
}
