// The interrupt lines 1 and 2 of the USB host controller, made by a timer.
//
// AppleUSBXHCI (26C91 and 26C62) asks its provider for the lines 0 to 7 (start, 0xb461890) and gives each its interrupter: 0 has commands and
// ports, 1 the transfers, 2 the isochronous ones. The stock device tree of this tablet has one line for the host (dwc3@a600000, SPI 0x85) and it
// reports interrupter 0 only. Without the other two Apple's driver looks at a finished transfer when its 5 s timeout ends, and a USB drive
// never becomes a disk (seen on 2026-12-30). So the provider says that it has them, and calls their handlers from a timer.
#pragma once
#include <stdint.h>

constexpr int kPadUsbPolledLines = 2;                   // sources 1 and 2
constexpr uint64_t kPadUsbPollShortest = 125000;        // ns, one microframe of USB
constexpr uint64_t kPadUsbPollLongest = 4000000;
constexpr uint32_t kPadUsbEventBusy = 1u << 3;          // xHCI 5.5.2.3.3, ERDP: the controller has told of an event and nobody has taken it

// An event is seen after at most an eighth more than the time it took, and never later than kPadUsbPollLongest.
constexpr uint64_t padUsbPollDelay(uint64_t quiet) {
    const uint64_t delay = quiet / 8;
    return delay < kPadUsbPollShortest ? kPadUsbPollShortest : delay > kPadUsbPollLongest ? kPadUsbPollLongest : delay;
}

// The caller holds one lock around every call, also while the handlers run: after remove() returned, none of them is running.
template <typename Action, typename Target>
struct PadUsbEventLines {
    struct Line {
        Action action;
        Target target;
        void *refcon;
        bool enabled;
        uint32_t taken;                                 // ERDP at the last look, without its flags
    };
    Line line[kPadUsbPolledLines] = {};
    uint64_t lastEvent = 0;
    uint32_t polls = 0, events = 0;

    static bool has(int source) { return source >= 1 && source <= kPadUsbPolledLines; }
    bool add(int source, Target target, Action action, void *refcon) {
        if (!has(source) || !action || line[source - 1].action) return false;
        line[source - 1] = {action, target, refcon, false, 0};
        return true;
    }
    void remove(int source) {
        if (has(source)) line[source - 1] = {};
    }
    // True when the timer has to be started.
    bool enable(int source, bool on, uint64_t now) {
        if (!has(source) || !line[source - 1].action) return false;
        line[source - 1].enabled = on;
        if (on) lastEvent = now;
        return on;
    }
    bool wanted() const {
        for (const Line &l : line) if (l.enabled) return true;
        return false;
    }
    // One look. `erdpOf(source)` reads the low word of ERDP, `call(line, source)` does what the interrupt would. Times are in ns.
    // Returns the time to the next look, 0 for none.
    template <typename ErdpOf, typename Call>
    uint64_t poll(uint64_t now, ErdpOf erdpOf, Call call) {
        if (!wanted()) return 0;
        ++polls;
        for (int i = 0; i < kPadUsbPolledLines; ++i) {
            Line &l = line[i];
            if (!l.enabled) continue;
            const uint32_t erdp = erdpOf(i + 1);
            if (erdp != ~0u) {                          // ~0: the registers do not answer
                const uint32_t taken = erdp & ~15u;
                if (taken != l.taken || (erdp & kPadUsbEventBusy)) {
                    if (l.taken) ++events;              // the first look only learns where the ring is
                    lastEvent = now;
                }
                l.taken = taken;
            }
            call(l, i + 1);                             // always: an event without the flag must not be lost
        }
        return padUsbPollDelay(now > lastEvent ? now - lastEvent : 0);
    }
};
