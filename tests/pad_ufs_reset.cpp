// SPDX-License-Identifier: BSD-2-Clause-Patent
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package tests/pad_ufs_reset.cpp -o /tmp/t && /tmp/t
// The reset sequence against a made-up controller, PHY and storage chip that object to steps in the wrong order.
#include "PadUfsReset.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
using namespace PadUfsReset;

struct Board {
    std::map<unsigned, uint32_t> r, ph;
    std::map<uint32_t, uint32_t> here, there;       // UniPro attributes of the controller and of the storage chip
    std::vector<std::string> log;
    uint64_t now = 0, pinAt = 0, coreAt = 0, phyHeldAt = 0;
    bool coreReset = false, pinLow = false, irq = true, linked = true, phyReset = false, phyRunning = true, keys = true, dead = false, inited = true;
    bool queuesUp = true;
    unsigned pins = 0, cores = 0, links = 0;
    // faults
    unsigned failLinks = 0, failCores = 0;
    bool noPhy = false, noPower = false, noUnit = false, noHce = false, wrongLanes = false, noNop = false, stuckInit = false, noUic = false, fatalAtEnd = false, cryptoFails = false;

    void link(uint32_t gear, uint32_t rate) {
        here = { {0xd002, 0x012c0100}, {0x9007, 0x0c}, {0xa00b, 0x3ff}, {0x9004, 0x1ff}, {0x15a8, 5}, {0x15a7, 0x10}, {0x1583, gear}, {0x1568, gear}, {0x1580, 2}, {0x1560, 2},
                 {0x156a, rate}, {0x1571, 0x11}, {0x1561, 2}, {0x1581, 2}, {0x41, 1} };
        there = { {0x15a8, 6}, {0x15a7, 0x11} };
    }
    Board(uint32_t gear = 5, uint32_t rate = 2) {
        r = { {kCoreMhz, 300}, {kCfg0, 0x100}, {kCfg1, 0x84000001}, {kCfg2, 0xff}, {kVersion, 0x60000000}, {kAh8Cfg, 0x1800}, {kAhit, 0}, {kControl, 3}, {kHost, 0x10f}, {kStatus, 0}, {kEnable, 1u << 20} };
        link(gear, rate);
        for (const Reg &x : kPhyTable) ph[x.offset] = x.value;
        for (const Reg &x : kPhyLane2) ph[x.offset] = x.value;
        if (rate == 2) for (const Reg &x : kPhyRateB) ph[x.offset] = x.value;
        if (gear <= 4) for (const Reg &x : kPhyGear4) ph[x.offset] = x.value;
        ph[kPhyReady] = 1;
    }
    void say(const char *s) { log.push_back(s); }
    uint32_t hc(uint32_t o) {
        assert(!coreReset && "a register was read while the controller is held in reset");
        if (o == kHost) return linked ? 0x10f : 0x0e;
        return r[o];
    }
    void uicCommand(uint32_t op) {
        assert((r[kControl] & 1) && !coreReset);
        if (noUic) return;
        const uint32_t id = r[kUic + 4] >> 16, v = r[kUic + 12];
        uint32_t result = 0;
        auto &side = (op == PeerGet || op == PeerSet) ? there : here;
        if (op == Get || op == PeerGet) { if (side.count(id)) r[kUic + 12] = side[id]; else result = 1; }
        else if (op == Set || op == PeerSet) {
            if (op == PeerSet) assert(linked);
            if (id == 0x1571) {
                assert(linked && inited && v == 0x11 && here[0x15d4] == (here[0x1583] >= 4 ? 1u : 3u) && (r[kCfg1] & kCfg1RefClock));
                if (!noPower) { r[kStatus] |= kPowerDone; here[id] = v; say("power"); }
            } else { side[id] = v; }
        } else if (op == LinkStart) {
            ++links;
            assert(phyRunning && !pinLow && here[0x41] == 1 && here.count(0xd002) && here.count(0x9007) && here[0x155e] == 0 && r[kCoreMhz]);
            if (failLinks) { --failLinks; result = 1; }
            else { linked = true; here[0x1561] = 2; here[0x1581] = wrongLanes ? 1 : 2; say("link"); }
        } else assert(!"UIC command");
        r[kUic + 8] = result;
        r[kStatus] |= kUicDone;
    }
    void hc(uint32_t o, uint32_t v) {
        assert(!coreReset && "a register was written while the controller is held in reset");
        if (o == kStatus) { r[o] &= ~v; return; }
        if (o == kUic) { uicCommand(v); return; }
        if (o == kCfg1) {
            const bool reset = v & kCfg1PhyReset;
            if (reset != phyReset) {
                if (reset) { phyHeldAt = now; ph.clear(); phyRunning = false; say("phy reset"); }
                else assert(now - phyHeldAt >= 1000);
                phyReset = reset;
            }
        }
        if (o == kControl) {
            if (v & 1) {
                assert(phyRunning && !phyReset && !irq && (keys || !(v & 2)));
                assert(!(r[kCfg0] & 0x21) && (r[kCfg1] & 1));
                here = { {0x41, 1} };
                linked = false;
                if (noHce) v &= ~1u; else say("start");
            } else { queuesUp = false; linked = false; say("stop"); }
        }
        if (o == kEnable && v) assert(!"interrupts are for queues() to enable");
        r[o] = v;
    }
    uint32_t phy(uint32_t o) { assert(!coreReset); return ph[o]; }
    void phy(uint32_t o, uint32_t v) {
        assert(!coreReset);
        if (o == kPhyStart) {
            assert(!phyReset && ph[kPhyHold] == 0);
            if ((v & 1) && !noPhy) { ph[kPhyReady] = 1; phyRunning = true; say("phy"); }
        } else assert(phyReset && "the PHY is set up while it is held in reset");
        ph[o] = v;
    }
    void core(bool on) {
        assert(!irq);
        if (on) { assert(!(r[kControl] & 1)); ++cores; coreAt = now; say("core"); }
        else {
            assert(now - coreAt >= 200);
            const uint32_t version = r[kVersion];
            r.clear(); r[kVersion] = version; r[kCfg0] = 0x21; ph.clear(); here.clear(); linked = phyRunning = queuesUp = keys = false;
            if (failCores) --failCores;
        }
        coreReset = on;
    }
    void device(bool low) {
        assert(!coreReset && now - coreAt >= 1200);
        if (low) { ++pins; pinAt = now; say("device"); inited = false; there.clear(); }
        else assert(now - pinAt >= 10);
        pinLow = low;
    }
    void wait(uint32_t us) { now += us; }
    void quiet() { irq = false; }
    bool crypto() { assert(!(r[kControl] & 1)); if (cryptoFails) return false; keys = true; say("keys"); return true; }
    bool queues() { assert(linked && (r[kControl] & 1)); r[kEnable] = 1u << 20; irq = queuesUp = true; say("queues"); return true; }
    bool nop() { assert(queuesUp); say("nop"); return !noNop; }
    bool deviceInit() { inited = !stuckInit; say("init"); return inited; }
    bool unitReady() { assert(here[0x1571] == 0x11); say("ready"); if (fatalAtEnd) r[kStatus] |= 1u << 16; return !noUnit; }
    std::string story() { std::string s; for (auto &l : log) s += l + " "; return s; }
};

static const char *const kGood = "stop core phy reset phy keys start link queues nop init power ready ";

static void same(Board &before, Board &after)
{
    for (unsigned id : {0xd002, 0x9007, 0xa00b, 0x9004, 0x15a8, 0x15a7, 0x1583, 0x1568, 0x1580, 0x1560, 0x156a, 0x1571}) assert(before.here[id] == after.here[id]);
    for (unsigned id : {0x15a8, 0x15a7}) assert(before.there[id] == after.there[id]);
    for (unsigned o : {kCoreMhz, kCfg1, kCfg2, kAh8Cfg, kAhit, kControl, kEnable}) assert(before.r[o] == after.r[o]);
    for (const Reg &x : kPhyTable) assert(before.ph[x.offset] == after.ph[x.offset]);
}

int main()
{
    uint32_t tries = 0;
    for (uint32_t gear : {4u, 5u}) for (uint32_t rate : {1u, 2u}) for (bool pin : {false, true}) {
        Board b(gear, rate), was = b;
        Machine<Board> m(b);
        assert(m.take() && m.snap.complete && !m.snap.phyOther && b.log.empty());
        assert(m.run(pin, &tries) && tries == 1 && b.pins == pin);
        std::string want = kGood;
        if (pin) want.insert(want.find("phy reset"), "device ");
        assert(b.story() == want);
        same(was, b);
    }
    {   // A PHY that the boot firmware set up differently is only reported.
        Board b; b.ph[0x474] = 4; b.ph[0x88] = 0x40;
        Machine<Board> m(b);
        assert(m.take() && m.snap.phyOther == 2 && m.snap.phyFirst == (0x40u << 16 | 0x88));
    }
    // Without a needed value, or with the link in a slow mode, there is no reset and nothing is touched.
    for (unsigned id : {0xd002, 0x9007, 0x15a8, 0x1583, 0x1560, 0x156a, 0x1571}) {
        Board b; b.here.erase(id);
        Machine<Board> m(b);
        assert(!m.take() && m.snap.missing == 1 && !m.run(false, &tries) && m.failed == NoSnapshot && tries == 1 && b.log.empty());
    }
    { Board b; b.here[0x1571] = 0x22; Machine<Board> m(b); assert(!m.take()); }
    { Board b; b.here[0x1568] = 4; Machine<Board> m(b); assert(!m.take()); }
    { Board b; b.r[kCoreMhz] = 0; Machine<Board> m(b); assert(!m.take()); }
    // Values the controller may refuse are left out.
    { Board b; b.here.erase(0xa00b); b.there.clear(); Machine<Board> m(b); assert(m.take() && m.run(true, &tries) && !b.here.count(0xa00b) && b.there.empty()); }
    {   // The link needs three attempts, each with a fresh start of PHY and controller; then a second whole try.
        Board b; Machine<Board> m(b); assert(m.take());
        b.failLinks = 2; assert(m.run(false, &tries) && tries == 1 && b.links == 3 && b.cores == 1);
        b.failLinks = 3; assert(m.run(false, &tries) && tries == 2 && b.cores == 3);
    }
    // Every fault ends after five tries with its own step, without endless waiting, and the working state can still come back.
    const struct { bool Board::*fault; Step step; } faults[] = {
        { &Board::noPhy, PhyReady }, { &Board::cryptoFails, Crypto }, { &Board::noHce, ControllerStart }, { &Board::noUic, LaneIdle }, { &Board::wrongLanes, Lanes },
        { &Board::noNop, DeviceNop }, { &Board::stuckInit, DeviceInit }, { &Board::noPower, Speed }, { &Board::noUnit, UnitReady }, { &Board::fatalAtEnd, SpeedCheck } };
    for (const auto &f : faults) {
        Board b, was = b;
        Machine<Board> m(b); assert(m.take());
        b.*f.fault = true;
        assert(!m.run(true, &tries) && tries == 5 && m.failed == f.step && b.pins == 5);
        assert(b.now < 20000000);     // five tries; the commands that wait must not hang for minutes
        b.*f.fault = false;
        assert(m.run(true, &tries) && tries == 1);
        same(was, b);
    }
    {   // Unsaved writes: only what ended before the flush was sent counts, a late older flush takes nothing back.
        Unsaved u; assert(!u.any());
        u.wrote(); assert(u.any());
        const uint64_t first = u.mark(); u.wrote(); const uint64_t second = u.mark();
        u.flushed(first); assert(u.any());
        u.flushed(second); assert(!u.any());
        u.flushed(first); assert(!u.any());
        u.lose(); assert(!u.lost);           // a reset takes nothing when all is written
        u.wrote(); u.lose(); assert(u.lost);
    }
    {   // Three resets within a minute, not four. Afterwards again.
        Limit l; assert(l.allow(0) && l.allow(10000) && l.allow(20000) && !l.allow(30000) && !l.allow(59000) && l.allow(60001) && !l.allow(60002) && l.allow(70001));
    }
    puts("ok");
}
