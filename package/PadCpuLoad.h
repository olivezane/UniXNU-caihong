// SPDX-License-Identifier: BSD-2-Clause-Patent
// How much clock the work of a cluster needs, as the stock governor of OPD2404 works it out. No hardware access, so
// tests/pad_cpu_load.cpp runs it on a computer.
//
// Stock sources (17.0.0.101):
//   sched-walt.ko scale_exec_time: time counts by the clock it ran at (time * task_exec_scale >> 10). 16 ms windows.
//   cpufreq_uag.ko uag_gov_get_util takes that load (cpu_util_freq_walt); uag_gov_init sets hispeed_load to 90.
//   vendor/bin/init.kernel.post_boot-pineapple_default_2_3_2_1.sh: governor "uag", its hispeed_freq and target_loads.
#pragma once
#include <stdint.h>

constexpr unsigned kPadLoadDomains = 4;  // cpu0-1, cpu5-6, cpu7, cpu2-4
// hispeed_freq: where a cluster goes at least once it is busy for 90 % at its present clock.
constexpr uint32_t kPadHispeedKHz[kPadLoadDomains] = {1344000u, 1612800u, 1478400u, 1612800u};
// target_loads "80 2188800:95": from this clock on a cluster may be 95 % busy, below it 80 %. cpu0-1 only has 80.
constexpr uint32_t kPadTarget95KHz[kPadLoadDomains] = {UINT32_MAX, 2188800u, 2112000u, 2188800u};
constexpr uint32_t kPadHispeedBusy = 900u;             // per mille
constexpr uint64_t kPadLoadWindowNs = 15000000ull;     // 16 ms, less the jitter of a timer tick

// The load of one cluster in kHz: the clock that would do the same work without a pause.
struct PadLoadWindow {
    uint64_t ns = 0;
    uint64_t khzNs = 0;
    uint32_t loadKHz = 0;   // last full window
    uint8_t busyTicks = 0;  // ticks in a row at or above kPadHispeedBusy

    // clockKHz: the clock during the tick. busyPm: the busiest core of the cluster, per mille.
    void tick(uint32_t clockKHz, uint32_t busyPm, uint64_t tickNs)
    {
        if (busyPm > 1000u) busyPm = 1000u;
        if (busyPm < kPadHispeedBusy) busyTicks = 0;
        else if (busyTicks < 255u) ++busyTicks;
        const uint32_t now = static_cast<uint32_t>(static_cast<uint64_t>(clockKHz) * busyPm / 1000u);
        ns += tickNs;
        khzNs += static_cast<uint64_t>(now) * tickNs;
        if (ns >= kPadLoadWindowNs) {
            loadKHz = static_cast<uint32_t>(khzNs / ns);
            ns = 0;
            khzNs = 0;
        }
        // Work that fills its core does not wait for the end of the window.
        if (saturated() && loadKHz < now) loadKHz = now;
    }
    bool saturated() const { return busyTicks >= 2u; }
};

// The lowest of the levels (rising) that carries the load at the stock target.
inline unsigned padLoadLevel(unsigned d, const uint32_t *khz, unsigned count, uint32_t loadKHz, bool saturated)
{
    unsigned at = 0;
    while (at + 1 < count &&
           (static_cast<uint64_t>(khz[at]) * (khz[at] >= kPadTarget95KHz[d] ? 95u : 80u) < static_cast<uint64_t>(loadKHz) * 100u ||
            (saturated && khz[at] < kPadHispeedKHz[d]))) ++at;
    return at;
}

// Work that never fills a core, whatever the clock: a thread that hops from core to core, short programs one after
// the other, or threads that wait for each other. By load alone the clock would fall and fall. Such work shows as
// one core's worth of time (the sum over all cores stays near 1000), or as four or more fast cores that are busy together.
struct PadSpreadWork {
    uint8_t score = 0;
    bool active = false;

    void tick(uint32_t sumPm, uint32_t topPm, unsigned fastCoresBusy)
    {
        const bool one = sumPm >= 850u && sumPm <= 1200u;
        if (one && topPm >= kPadHispeedBusy && fastCoresBusy < 4u) return;  // may be a thread between two hops
        if (one || fastCoresBusy >= 4u) {
            if (score < 24u) ++score;
        } else {
            score = score > 3u ? static_cast<uint8_t>(score - 3u) : 0u;
        }
        if (score >= 16u) active = true;
        else if (!score) active = false;
    }
};

// The rules for L3, memory and core rotation were tuned with the share of busy time at the old clocks. Those followed
// clock = highest * busy * 1.25, so the same work showed there as busy = sqrt(load / highest / 1.25).
inline uint32_t padOldBusy(uint32_t loadKHz, uint32_t maxKHz)
{
    if (!maxKHz) return 0;
    const uint64_t square = static_cast<uint64_t>(loadKHz) * 800000u / maxKHz;
    uint32_t root = 0;
    while (static_cast<uint64_t>(root + 1u) * (root + 1u) <= square && root < 1000u) ++root;
    return root;
}
