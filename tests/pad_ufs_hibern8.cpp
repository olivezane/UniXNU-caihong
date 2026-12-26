// SPDX-License-Identifier: BSD-2-Clause-Patent
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package tests/pad_ufs_hibern8.cpp -o /tmp/t && /tmp/t
#include "PadUfsHibern8.h"
#include <cassert>
#include <cstdio>
#include <map>
using namespace PadHibern8;

struct Controller {
    std::map<uint32_t, uint32_t> reg;
    bool asleep = false, silent = false, forget = false;
    uint32_t refuse = 0, power = kPowerLocal, exitFailures = 0, slow = 0;
    uint32_t due = 0, bits = 0, waited = 0, commands = 0;
    Controller() { reg[kHost] = kDevicePresent | 0xe; reg[kListBase] = 0x1000; reg[kMemoryConfig] = 7; reg[kEnable] = 1u << 20; }
    uint32_t read(uint32_t o) { return reg[o]; }
    void wait(uint32_t us) { waited += us; if (bits && waited >= due) { reg[kStatus] |= bits; bits = 0; } }
    void write(uint32_t o, uint32_t v) {
        if (o == kStatus) { reg[o] &= ~v; return; }
        reg[o] = v;
        if (o != kUicCommand) return;
        ++commands;
        assert(!reg[kDoorbell] && !reg[kAhit]);
        assert(v == kEnter || v == kExit);
        if (silent) return;
        if (v == kExit && exitFailures) { --exitFailures; return; }
        due = waited + slow;
        reg[kUicCommand + 8] = refuse;
        if (refuse) { bits = kUicDone; if (!slow) wait(0); return; }
        assert(asleep == (v == kExit));
        asleep = v == kEnter;
        reg[kHost] = (reg[kHost] & ~0x700u) | power << 8;
        power = kPowerLocal;
        bits = kUicDone | (asleep ? kEntered : kLeft);
        if (!slow) wait(0);
        if (asleep && forget) reg[kListBase] = 0;
    }
};
#define LINK Controller c; Link<Controller> l(c)
int main() {
    { LINK; c.reg[kAhit] = 0xc96; c.slow = 300;
      assert(l.park(0) && c.asleep && l.parked && !c.reg[kAhit]); assert(l.park(0) && c.commands == 1);
      assert(l.wake() && !c.asleep && c.reg[kAhit] == 0xc96 && l.enters == 1 && l.exits == 1 && !(c.reg[kStatus] & kUicBits));
      assert(l.wake() && c.commands == 2); }
    { LINK; assert(!l.park(1) && l.enterError == kBusy && !c.commands); }
    { LINK; c.reg[kDoorbell] = 4; assert(!l.park(0) && l.enterError == kBusy && !c.commands); }
    { LINK; c.reg[kStatus] = kUicDone; assert(!l.park(0) && l.enterError == kBusy && !c.commands); }     // somebody else's command
    { LINK; c.reg[kStatus] = 1u << 16; assert(!l.park(0) && l.enterError == kNotReady && !c.commands); }
    { LINK; c.reg[kStatus] = 1u << 2; assert(l.park(0) && l.wake()); }        // an old link event is no reason to refuse
    { LINK; c.reg[kHost] = 0xe; assert(!l.park(0) && l.enterError == kNotReady && !c.commands); }
    { LINK; c.reg[kAhit] = 5; c.refuse = 3; assert(!l.park(0) && l.enterError == kRefused && l.lastCode == 3 && !l.parked && c.reg[kAhit] == 5); }
    { LINK; c.power = 4; assert(!l.park(0) && l.enterError == kPowerRefused && !c.asleep); }           // half asleep: woken again
    { LINK; c.silent = true; assert(!l.park(0) && l.enterError == kNoAnswer && l.parked && c.waited < 100000); c.silent = false; c.asleep = true;
      assert(l.wake() && !l.parked); }
    { LINK; assert(l.park(0)); c.exitFailures = 2; assert(l.wake() && l.exitTries == 3); }
    { LINK; assert(l.park(0)); c.exitFailures = 9; assert(!l.wake() && l.parked && l.exitError == kNoAnswer && c.waited < 100000); }
    { LINK; c.forget = true; assert(l.park(0)); assert(!l.wake() && l.exitError == kMemory); }
    puts("ok");
}
