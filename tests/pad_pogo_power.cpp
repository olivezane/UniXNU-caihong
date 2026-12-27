// SPDX-License-Identifier: BSD-2-Clause-Patent
// The keyboard's power against a model of the keyboard's own firmware (KA026_A_1.5.7, see PadPogoPower.h).
#include <assert.h>
#include <stdio.h>
#include "../package/PadPogoPower.h"

static constexpr uint64_t kMs = 19200;      // the timer runs at 19.2 MHz

struct Keyboard {
    bool attached = false;
    unsigned with = 0, without = 0, missed = 0, restarts = 0;
    void tick(bool power, bool wire) {      // every 100 ms
        with = power ? with + 1 : 0; without = power ? 0 : without + 1;
        if (!attached && with >= 3) { attached = true; missed = 0; }
        if (attached && without >= 3) attached = false;
        if (attached && (missed = wire && power ? 0 : missed + 1) >= 30) { ++restarts; attached = false; with = missed = 0; }
    }
};
struct Old {                                // before: 3 s without a frame, 0.1 s off, three low readings
    uint64_t last = 0, until = 0; unsigned low = 0;
    explicit Old(uint64_t) {}
    void on(uint64_t t) { last = t; }
    void off(uint64_t t) { until = t + 100 * kMs; low = 0; }
    void heard(uint64_t t) { last = t; }
    bool dead(uint64_t t) { return t - last >= 3000 * kMs; }
    bool start(uint64_t t, bool l) { if (t < until) return false; low = l ? low + 1 : 0; return low >= 3; }
};
struct New : PadPogoPower { using PadPogoPower::PadPogoPower; void heard(uint64_t) { PadPogoPower::heard(); } };

struct Result { unsigned restarts, cuts; uint64_t longestOn, shortestOff; bool on; };
// wire(ms): data arrives. there(ms): the line is low, a keyboard sits on the contacts. phase: where the keyboard's 100 ms fall.
template <class P, class W, class T> static Result run(unsigned ms, unsigned phase, W wire, T there) {
    P p(1000 * kMs); Keyboard k; bool on = false; uint64_t since = 0; Result r{0, 0, 0, UINT64_MAX, false};
    for (unsigned t = 0; t < ms; t += 10) {
        const uint64_t now = (t + 1000) * kMs;
        if (t % 100 == phase) { k.tick(on && there(t), wire(t)); if (on && wire(t) && k.attached) p.heard(now); }
        if (!on) {
            if (p.start(now, there(t))) { p.on(now); on = true; if (r.cuts && t - since < r.shortestOff) r.shortestOff = t - since; since = t; }
        } else if (p.dead(now)) {
            p.off(now); on = false; ++r.cuts; if (t - since > r.longestOn) r.longestOn = t - since; since = t;
        }
    }
    r.restarts = k.restarts; r.on = on; return r;
}

int main() {
    auto yes = [](unsigned) { return true; }; auto no = [](unsigned) { return false; };
    for (unsigned phase = 0; phase < 100; phase += 10) {
        const Result was = run<Old>(60000, phase, no, yes), is = run<New>(60000, phase, no, yes);
        if (!phase) printf("dead wire, 60 s: before %u restarts, now %u (on at most %u ms, off at least %u ms)\n", was.restarts, is.restarts, unsigned(is.longestOn), unsigned(is.shortestOff));
        assert(was.restarts >= 10);                                             // the fault
        assert(!is.restarts && is.cuts >= 15 && is.longestOn < 2700 && is.shortestOff >= 600);
        const Result good = run<New>(60000, phase, yes, yes);
        assert(!good.restarts && !good.cuts && good.on);
        // Taken off at 10 s, back at 14 s, and lifted for only 0.3 s at 30 s.
        const Result moved = run<New>(60000, phase, yes, [](unsigned t) { return !((t >= 10000 && t < 14000) || (t >= 30000 && t < 30300)); });
        assert(!moved.restarts && moved.on);
        // The wire is silent for 5 s and then works again.
        const Result back = run<New>(60000, phase, [](unsigned t) { return t < 20000 || t > 25000; }, yes);
        assert(!back.restarts && back.on && back.cuts >= 1 && back.cuts <= 3);
        assert(!run<New>(10000, phase, no, no).on);
    }
    PadPogoPower p(1000 * kMs); p.on(0);                                        // a worker that was held up for 5 s does not cut the power
    assert(!p.dead(5000 * kMs)); p.heard(); assert(p.silent == 0);
    puts("pad_pogo_power: OK");
}
