// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -I package tests/pad_cpu_load.cpp -o /tmp/t && /tmp/t
// The load rules of PadCpuLoad.h, then a model of the clock control in PadCpuFreq.cpp with typical work, new way and old way.
#include "PadCpuLoad.h"
#include <algorithm>
#include <assert.h>
#include <functional>
#include <memory>
#include <stdio.h>
#include <vector>

namespace {
// Levels of the tablet, thinned out: lowest, highest and the ones the rules name.
const std::vector<uint32_t> kLut[4] = {
    {364800, 556800, 672000, 787200, 902400, 1017600, 1132800, 1248000, 1344000, 1459200, 1574400, 1689600, 1804800, 1920000, 2035200, 2265600},
    {499200, 614400, 729600, 844800, 960000, 1075200, 1190400, 1286400, 1401600, 1497600, 1612800, 1708800, 1824000, 1920000, 2035200, 2131200, 2188800, 2246400, 2323200, 2438400, 2515200, 2572800, 2707200, 2841600, 2956800},
    {480000, 576000, 672000, 787200, 902400, 1017600, 1132800, 1248000, 1363200, 1478400, 1593600, 1708800, 1824000, 1939200, 2035200, 2112000, 2169600, 2246400, 2304000, 2438400, 2515200, 2688000, 2841600, 3052800, 3302400},
    {499200, 614400, 729600, 844800, 960000, 1075200, 1190400, 1286400, 1401600, 1497600, 1612800, 1708800, 1824000, 1920000, 2035200, 2131200, 2188800, 2246400, 2323200, 2438400, 2572800, 2707200, 2841600, 2995200, 3148800}};
const unsigned kDom[8] = {0, 0, 3, 3, 3, 1, 1, 2};

struct Control {
    bool scaled, framing;
    unsigned cur[4], down[4] = {};
    uint64_t ewma[4] = {};
    unsigned streak[4] = {};
    uint32_t core[8] = {};
    PadLoadWindow load[4];
    PadSpreadWork spread;
    unsigned anchoredTicks = 0;
    explicit Control(bool s, bool f) : scaled(s), framing(f) { for (unsigned d = 0; d < 4; ++d) cur[d] = 0; }
    uint32_t khz(unsigned d) const { return kLut[d][cur[d]]; }
    void tick(const uint32_t (&b)[8], uint64_t ns)
    {
        uint64_t busy[4] = {};
        uint32_t sum = 0, top = 0;
        unsigned fast = 0;
        for (unsigned c = 0; c < 8; ++c) {
            busy[kDom[c]] = std::max<uint64_t>(busy[kDom[c]], b[c]);
            sum += b[c];
            top = std::max(top, b[c]);
            core[c] = (core[c] * 7 + b[c]) / 8;
            if (c >= 2 && core[c] >= 600) ++fast;
        }
        spread.tick(sum, top, fast);
        for (unsigned d = 0; d < 4; ++d) {
            load[d].tick(khz(d), static_cast<uint32_t>(busy[d]), ns);
            streak[d] = busy[d] >= 880 ? std::min(8u, streak[d] + 1) : 0;
            ewma[d] = streak[d] >= 2 ? (ewma[d] + busy[d] * 3) / 4 : (ewma[d] * 3 + busy[d]) / 4;
        }
        const bool now = scaled && !spread.active;
        anchoredTicks += !now;
        const uint64_t maxP = std::max({ewma[1], ewma[2], ewma[3]});
        for (unsigned d = 0; d < 4; ++d) {
            const auto &l = kLut[d];
            const unsigned n = static_cast<unsigned>(l.size());
            unsigned want = n - 1;
            auto up = [&](uint64_t f) { while (want + 1 < n && l[want] < f) ++want; };
            if (now) {
                want = padLoadLevel(d, l.data(), n, load[d].loadKHz, load[d].saturated());
            } else {
                if (ewma[d] < 800) { want = 0; up(uint64_t(l[n - 1]) * ewma[d] * (framing && d ? 130 : 125) / 100000); }
                if (maxP >= 700 && d && (ewma[d] >= 150 || busy[d] >= 150)) up(uint64_t(l[n - 1]) * (ewma[d] >= 300 || busy[d] >= 300 ? 100 : 85) / 100);
            }
            if (framing) up(uint64_t(l[n - 1]) * (!now && d && ewma[d] >= 320 ? 55 : 35) / 100);
            if (want > cur[d]) { cur[d] = want; down[d] = 0; }
            else if (want < cur[d]) { if (++down[d] >= 5) { cur[d] = want; down[d] = 0; } }
            else down[d] = 0;
        }
    }
};

struct Result { double mhz[4]; double work; double anchored; unsigned firstMax; };
// step(ms, speed of each core in cycles per 0.1 ms, busy flags) is called every 0.1 ms.
using Step = std::function<double(double, const double (&)[8], bool (&)[8])>;
Result run(bool scaled, bool framing, double ms, const Step &step, double settle = 500)
{
    Control g(scaled, framing);
    Result r{};
    unsigned on[8] = {}, n = 0, ticks = 0;
    double counted = 0;
    r.firstMax = ~0u;
    for (double t = 0; t < ms; t += 0.1) {
        double speed[8];
        bool busy[8] = {};
        for (unsigned c = 0; c < 8; ++c) speed[c] = g.khz(kDom[c]) * 0.1;
        const double w = step(t, speed, busy);
        if (t >= settle) { r.work += w; counted += 0.1; for (unsigned d = 0; d < 4; ++d) r.mhz[d] += g.khz(d) / 1000.0 * 0.1; }
        for (unsigned c = 0; c < 8; ++c) on[c] += busy[c];
        if (++n == 80) {
            uint32_t b[8];
            for (unsigned c = 0; c < 8; ++c) { b[c] = on[c] * 1000 / n; on[c] = 0; }
            g.tick(b, 8000000);
            n = 0;
            ++ticks;
            if (r.firstMax == ~0u && g.khz(3) >= 2400000) r.firstMax = ticks * 8;
        }
    }
    for (double &m : r.mhz) m /= counted;
    r.anchored = 100.0 * g.anchoredTicks / ticks;
    return r;
}
void show(const char *name, const Result &a, const Result &b)
{
    printf("%-34s old %4.0f %4.0f %4.0f  new %4.0f %4.0f %4.0f MHz (cpu5-6, cpu7, cpu2-4)  work %.2f  old way %.0f%%\n", name,
           a.mhz[1], a.mhz[2], a.mhz[3], b.mhz[1], b.mhz[2], b.mhz[3], b.work / a.work, b.anchored);
}
}  // namespace

int main()
{
    // Levels: 80 % below 2188.8 MHz, 95 % from there, and the jump to hispeed_freq only when the core is full.
    const auto &l = kLut[3];
    const unsigned n = static_cast<unsigned>(l.size());
    assert(l[padLoadLevel(3, l.data(), n, 0, false)] == 499200);
    assert(l[padLoadLevel(3, l.data(), n, 815280, false)] == 1075200);   // 1896 MHz, 43 % busy
    assert(l[padLoadLevel(3, l.data(), n, 1600000, false)] == 2035200);
    assert(l[padLoadLevel(3, l.data(), n, 2079360, false)] == 2188800);
    assert(l[padLoadLevel(3, l.data(), n, 2079361, false)] == 2246400);
    assert(l[padLoadLevel(3, l.data(), n, 499200, true)] == 1612800);
    assert(l[padLoadLevel(3, l.data(), n, 9999999, true)] == 3148800);
    assert(kLut[0][padLoadLevel(0, kLut[0].data(), 16, 1700000, false)] == 2265600);  // cpu0-1 stay at 80 %
    // The load does not depend on the clock it was measured at, and a full core counts at once.
    PadLoadWindow a, b;
    for (int i = 0; i < 2; ++i) { a.tick(2000000, 300, 8000000); b.tick(1000000, 600, 8000000); }
    assert(a.loadKHz == 600000 && b.loadKHz == 600000);
    PadLoadWindow c;
    c.tick(500000, 1000, 1000000); assert(!c.saturated() && c.loadKHz == 0);
    c.tick(500000, 1000, 1000000); assert(c.saturated() && c.loadKHz == 500000);
    // Old numbers for the old rules: clock = highest * busy * 1.25 gives the same share back.
    for (uint32_t busy : {100u, 220u, 350u, 600u, 700u}) {
        const uint32_t clock = static_cast<uint32_t>(3000000ull * busy * 125 / 100000);
        const uint32_t back = padOldBusy(static_cast<uint32_t>(uint64_t(clock) * busy / 1000), 3000000);
        assert(back + 2 >= busy && back <= busy + 1);
    }
    assert(padOldBusy(1, 0) == 0 && padOldBusy(3000000, 3000000) == 894);

    // Frames at 60 Hz: 6 million cycles each on cpu3 and cpu7, every one must be ready before the next.
    unsigned late = 0;
    auto frames = [&](double period, double cycles) -> Step {
        struct State { double left[2] = {0, 0}, next = 0; };
        auto s = std::make_shared<State>();
        return [=, &late](double t, const double (&speed)[8], bool (&busy)[8]) {
            if (t >= s->next) { s->next += period; for (double &x : s->left) { if (x > 0 && t > 500) ++late; x += cycles; } }
            double w = 0;
            const unsigned core[2] = {3, 7};
            for (unsigned i = 0; i < 2; ++i) if (s->left[i] > 0) { busy[core[i]] = true; const double x = std::min(s->left[i], speed[core[i]]); s->left[i] -= x; w += x; }
            return w;
        };
    };
    for (double cycles : {3e6, 6e6, 12e6, 20e6}) {
        const Result o = run(false, true, 5000, frames(16.67, cycles));
        late = 0;
        const Result r = run(true, true, 5000, frames(16.67, cycles));
        char name[64];
        snprintf(name, sizeof(name), "60 frames/s, %.0f M cycles, late %u", cycles / 1e6, late);
        show(name, o, r);
        assert(late == 0);
        assert(r.mhz[3] <= o.mhz[3] + 1 && r.mhz[2] <= o.mhz[2] + 1);
    }
    // A film: 24 frames a second.
    {
        const Result o = run(false, true, 5000, frames(41.7, 15e6));
        late = 0;
        const Result r = run(true, true, 5000, frames(41.7, 15e6));
        show("24 frames/s, 15 M cycles", o, r);
        assert(late == 0 && r.mhz[3] < o.mhz[3]);
    }
    // One thread that never stops, always on cpu3.
    const Step one = [](double, const double (&s)[8], bool (&busy)[8]) { busy[3] = true; return s[3]; };
    Result o = run(false, false, 3000, one), r = run(true, false, 3000, one);
    show("one full thread", o, r);
    printf("  above 2.4 GHz after %u ms, before %u ms\n", r.firstMax, o.firstMax);
    assert(r.work > o.work * 0.99 && r.firstMax <= 100);
    // The same thread hops between cpu2, cpu5 and cpu7, or short programs follow each other.
    for (double stay : {1.7, 5.3, 13.0}) {
        const Step hop = [=](double t, const double (&s)[8], bool (&busy)[8]) {
            const unsigned c = (const unsigned[]){2, 5, 7}[static_cast<unsigned>(t / stay) % 3];
            busy[c] = true;
            return s[c];
        };
        o = run(false, false, 4000, hop); r = run(true, false, 4000, hop);
        char name[64];
        snprintf(name, sizeof(name), "one thread, hops every %.1f ms", stay);
        show(name, o, r);
        assert(r.work > o.work * 0.97);
    }
    // Six threads on the fast cores that wait for the slowest one after each share of work.
    for (double share : {2e6, 8e6, 30e6}) {
        auto barrier = [=]() -> Step {
            auto left = std::make_shared<std::vector<double>>(8, share);
            return [=](double, const double (&s)[8], bool (&busy)[8]) {
                double w = 0, most = 0;
                for (unsigned c = 2; c < 8; ++c) if ((*left)[c] > 0) { busy[c] = true; const double x = std::min((*left)[c], s[c] * (c == 7 ? 1.6 : 1)); (*left)[c] -= x; w += x; }
                for (unsigned c = 2; c < 8; ++c) most = std::max(most, (*left)[c]);
                if (most <= 0) std::fill(left->begin(), left->end(), share);
                return w;
            };
        };
        o = run(false, false, 4000, barrier()); r = run(true, false, 4000, barrier());
        char name[64];
        snprintf(name, sizeof(name), "6 threads that wait, %.0f M cycles", share / 1e6);
        show(name, o, r);
        assert(r.work > o.work * 0.97);
    }
    // One frame goes through three programs in turn (page, graphics helper, window server). Time from start to end.
    for (double cycles : {2e6, 4e6, 6e6}) {
        double worst = 0, sum = 0;
        unsigned count = 0;
        auto relay = [&]() -> Step {
            struct State { double left[3] = {0, 0, 0}, next = 0, start = 0; unsigned at = 3; };
            auto s = std::make_shared<State>();
            return [=, &worst, &sum, &count](double t, const double (&speed)[8], bool (&busy)[8]) {
                if (t >= s->next && s->at == 3) { s->start = s->next; while (s->next <= t) s->next += 16.67; s->at = 0; for (double &x : s->left) x = cycles; }
                if (s->at == 3) return 0.0;
                const unsigned c = (const unsigned[]){3, 5, 7}[s->at];
                busy[c] = true;
                const double x = std::min(s->left[s->at], speed[c]);
                s->left[s->at] -= x;
                if (s->left[s->at] <= 0 && ++s->at == 3 && t > 500) { worst = std::max(worst, t - s->start); sum += t - s->start; ++count; }
                return x;
            };
        };
        o = run(false, true, 5000, relay());
        const double oldMean = sum / count, oldWorst = worst;
        worst = sum = 0; count = 0;
        r = run(true, true, 5000, relay());
        char name[64];
        snprintf(name, sizeof(name), "relay of 3, %.0f M cycles each", cycles / 1e6);
        show(name, o, r);
        printf("  one frame takes %.1f ms, at most %.1f (before %.1f, %.1f)\n", sum / count, worst, oldMean, oldWorst);
        assert(worst < 16.67);
    }
    // Two or three threads that wait for each other: the stock governor has no rule for them either.
    for (unsigned threads : {2u, 3u}) {
        auto barrier = [=]() -> Step {
            auto left = std::make_shared<std::vector<double>>(8, 8e6);
            return [=](double, const double (&s)[8], bool (&busy)[8]) {
                const unsigned core[3] = {7, 3, 5};
                double w = 0, most = 0;
                for (unsigned i = 0; i < threads; ++i) { const unsigned c = core[i]; if ((*left)[c] > 0) { busy[c] = true; const double x = std::min((*left)[c], s[c] * (c == 7 ? 1.6 : 1)); (*left)[c] -= x; w += x; } most = std::max(most, (*left)[c]); }
                if (most <= 0) std::fill(left->begin(), left->end(), 8e6);
                return w;
            };
        };
        o = run(false, false, 4000, barrier()); r = run(true, false, 4000, barrier());
        char name[64];
        snprintf(name, sizeof(name), "%u threads that wait", threads);
        show(name, o, r);
        assert(r.work > o.work * 0.9);
    }
    // Mixed work: short jobs of random size on random cores, frames all the time. How long does a job take?
    for (double gap : {12.0, 6.0, 3.0}) {
        double wait = 0;
        unsigned done = 0;
        auto mixed = [&]() -> Step {
            struct Job { double left, start; };
            struct State { std::vector<Job> q[8]; double next = 0; uint64_t seed = 1; };
            auto s = std::make_shared<State>();
            return [=, &wait, &done](double t, const double (&speed)[8], bool (&busy)[8]) {
                auto rnd = [&] { s->seed = s->seed * 6364136223846793005ull + 1442695040888963407ull; return double(s->seed >> 40) / (1 << 24); };
                while (t >= s->next) {
                    s->next += gap * 2 * rnd();
                    const unsigned c = rnd() < 0.5 ? 7 : 2 + static_cast<unsigned>(rnd() * 5);
                    const double size = rnd();
                    s->q[c].push_back({(0.3 + 30 * size * size * size * size) * 1e6, t});
                }
                double w = 0;
                for (unsigned c = 0; c < 8; ++c) if (!s->q[c].empty()) {
                    busy[c] = true;
                    Job &j = s->q[c].front();
                    const double x = std::min(j.left, speed[c]);
                    j.left -= x; w += x;
                    if (j.left <= 0) { if (t > 500) { wait += t - j.start; ++done; } s->q[c].erase(s->q[c].begin()); }
                }
                return w;
            };
        };
        o = run(false, true, 20000, mixed());
        const double before = wait / done;
        wait = 0; done = 0;
        r = run(true, true, 20000, mixed());
        char name[64];
        snprintf(name, sizeof(name), "mixed jobs, one every %.0f ms", gap);
        show(name, o, r);
        printf("  a job takes %.1f ms (before %.1f)\n", wait / done, before);
        assert(r.work > o.work * 0.99 && r.mhz[2] < o.mhz[2] && r.mhz[3] < o.mhz[3]);
    }
    // A click: nothing, then one full thread. Cycles done after 100 ms.
    for (bool framing : {false, true}) {
        double got = 0;
        const Step click = [&](double t, const double (&s)[8], bool (&busy)[8]) { if (t < 1000 || t >= 1100) return 0.0; busy[7] = true; got += s[7]; return s[7]; };
        run(false, framing, 1200, click);
        const double before = got;
        got = 0;
        run(true, framing, 1200, click);
        printf("a click, %s: %.0f M cycles in 100 ms (before %.0f)\n", framing ? "with frames" : "from idle", got / 1e6, before / 1e6);
        assert(got > before * 0.6);
    }
    puts("all right");
}
