#!/usr/bin/env python3
"""package/PadUsbEventLines.h: the lines 1 and 2 of the USB host, with a model of the controller and of Apple's driver."""
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
PROGRAM = r"""
#include "PadUsbEventLines.h"
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <initializer_list>
struct Host;
using Handler = void (*)(Host *, void *, int);
using Lines = PadUsbEventLines<Handler, Host *>;
// A ring of the controller: events posted and taken, ERDP with the busy flag as in xHCI 4.17.2.
struct Host {
    uint32_t posted[2] = {}, taken[2] = {}, calls[2] = {};
    uint64_t postedAt = 0, now = 0, worst = 0;
    bool flag = true;
    uint32_t dequeue(int s) const { return 0x9b250000u + (taken[s - 1] % 1024) * 16 + (flag && posted[s - 1] != taken[s - 1] ? 8 : 0); }
    void post(int s) { ++posted[s - 1]; postedAt = now; }
    static void handler(Host *h, void *, int s) {
        ++h->calls[s - 1];
        if (h->posted[s - 1] != h->taken[s - 1] && h->now - h->postedAt > h->worst) h->worst = h->now - h->postedAt;
        h->taken[s - 1] = h->posted[s - 1];
    }
};
static uint64_t look(Lines &l, Host &h) {
    return l.poll(h.now, [&](int s) { return h.dequeue(s); }, [](const Lines::Line &line, int s) { line.action(line.target, line.refcon, s); });
}
// `count` events, each `gap` ns after the one before was taken, as a drive answers one command after the other.
static uint64_t run(bool flag, uint64_t gap, unsigned count, int source, uint64_t *polls) {
    Lines l; Host h; h.flag = flag;
    assert(l.add(source, &h, Host::handler, nullptr));
    assert(l.enable(source, true, 0));
    uint64_t next = kPadUsbPollShortest, due = gap;
    unsigned done = 0;
    while (done < count) {
        const uint64_t at = h.now + next;
        if (due && due <= at) { h.now = due; h.post(source); due = 0; }
        h.now = at;
        const uint32_t before = h.taken[source - 1];
        next = look(l, h);
        assert(next >= kPadUsbPollShortest && next <= kPadUsbPollLongest);
        if (h.taken[source - 1] != before) { ++done; due = h.now + gap; }
    }
    if (polls) *polls = l.polls;
    return h.worst;
}
int main() {
    assert(padUsbPollDelay(0) == 125000 && padUsbPollDelay(8000000) == 1000000 && padUsbPollDelay(~0ull) == 4000000);
    uint64_t polls = 0;
    for (bool flag : {true, false}) for (int source : {1, 2}) {
        assert(run(flag, 50000, 2000, source, nullptr) <= 125000);                  // a fast drive: within a microframe
        assert(run(flag, 5000000, 200, source, nullptr) <= 5000000 / 8 + 200000);   // 1 MB at 200 MB/s: an eighth more
        assert(run(flag, 300000000, 20, source, nullptr) <= 4000000);               // slow: never more than 4 ms, not 5 s
        run(flag, 1000000000, 20, source, &polls);
        assert(polls < 20 * 350);                                                   // about 250 looks in a quiet second
    }
    {   // Source 0 and what does not exist stay with the real line.
        Lines l; Host h;
        assert(!l.has(0) && l.has(1) && l.has(2) && !l.has(3) && !l.has(-1));
        assert(!l.add(0, &h, Host::handler, nullptr) && !l.add(3, &h, Host::handler, nullptr) && !l.add(1, &h, nullptr, nullptr));
        assert(!l.enable(1, true, 0) && look(l, h) == 0 && l.polls == 0);
        assert(l.add(1, &h, Host::handler, nullptr) && !l.add(1, &h, Host::handler, nullptr));
        assert(look(l, h) == 0 && h.calls[0] == 0);                                 // registered, not enabled
        assert(l.add(2, &h, Host::handler, nullptr) && l.enable(1, true, 0) && look(l, h) && h.calls[0] == 1 && h.calls[1] == 0);
        assert(l.enable(2, true, 0) && look(l, h) && h.calls[0] == 2 && h.calls[1] == 1);
        assert(!l.enable(1, false, 0) && look(l, h) && h.calls[0] == 2 && h.calls[1] == 2);
        l.remove(2);
        assert(look(l, h) == 0 && h.calls[1] == 2);                                 // the timer ends, nothing is called after remove()
        assert(l.add(2, &h, Host::handler, nullptr));                               // the next start of the controller
    }
    {   // Registers that do not answer keep the slow pace and still call.
        Lines l; Host h;
        l.add(1, &h, Host::handler, nullptr); l.enable(1, true, 0);
        for (h.now = 0; h.now < 100000000;)
            h.now += l.poll(h.now, [](int) { return ~0u; }, [](const Lines::Line &line, int s) { line.action(line.target, line.refcon, s); });
        assert(l.events == 0 && l.polls < 100 && h.calls[0] == l.polls);
    }
    puts("usb lines: ok");
}
"""


class UsbLines(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "lines.cpp").write_text(PROGRAM)
            subprocess.run(["clang++", "-std=gnu++20", "-Wall", "-Werror", "-fsanitize=address,undefined", f"-I{DEVICE / 'package'}",
                            stage / "lines.cpp", "-o", stage / "lines"], check=True)
            subprocess.run([stage / "lines"], check=True)

    def test_node(self):
        text = (DEVICE / "package/PadUsbDwc3.cpp").read_text()
        node = text[text.index("class QcomDwc3Nub : public IOService {"):text.index("OSDefineMetaClassAndStructors(QcomDwc3Nub")]

        def body(name):
            part = node[node.index(name):]
            return part[:part.index("\n    }\n")]
        # Handlers run, and lines go away, under the same lock.
        for name in ("static void look(", "IOReturn enableLine(", "IOReturn registerInterrupt(", "IOReturn unregisterInterrupt("):
            self.assertIn("IOLockLock(", body(name), name)
        # Edge: a level source would switch the line off and on for every event.
        kind = body("IOReturn getInterruptType(")
        self.assertLess(kind.index("kIOInterruptTypeEdge"), kind.index("kIOInterruptTypeLevel"))
        # Freed only after the last look, which must not ask for another.
        free = body("void free() override")
        self.assertLess(free.index("lines = {}"), free.index("thread_call_cancel_wait"))
        self.assertLess(free.index("thread_call_free"), free.index("IOLockFree"))
        # Only the host has the lines, and before Apple's driver asks for them.
        host = text[text.index("static void enterHost() {"):]
        self.assertEqual(text.count("nub->pollEventLines()"), 1)
        self.assertLess(host.index("nub->pollEventLines()"), host.index("host->start(nub)"))


if __name__ == "__main__":
    unittest.main()
