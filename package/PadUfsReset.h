// SPDX-License-Identifier: BSD-2-Clause-Patent
// Starts the UFS controller, its PHY and the link again when the controller does not answer any more.
//
// Order, delays and limits from the stock firmware 17.0.0.101 of this tablet:
//   ufs_qcom.ko    ufs_qcom_device_reset (0x8f94), ufs_qcom_hce_enable_notify, ufs_qcom_link_startup_notify (0x6fe0),
//                  ufs_qcom_pwr_change_notify (0x74a0), ufs_qcom_enable_hw_clk_gating (0xe2ec)
//   phy-qcom-ufs-qmp-v4-pineapple.ko  phy_calibrate, phy_cal_table_rate_A_g5, _rate_A_g4, _2nd_lane, _rate_B
//   boot.img       ufshcd_reset_and_restore (0x8c50b0), ufshcd_hba_stop, ufshcd_hba_enable, ufshcd_probe_hba (0x2e253c),
//                  ufshcd_change_power_mode (0x2dd6dc), ufshcd_uic_pwr_ctrl
//   gcc-pineapple.ko  gcc_pineapple_resets[0x19] = 0x177000 bit 0; pinctrl-pineapple.ko  pineapple_groups[210]: 0x0f1df000 bit 0
// What the stock kernel works out from its clock table and from the capabilities of the device was set up by the boot firmware here. Those
// values are read while the link works (Snapshot) and written again; without all the needed ones there is no reset.
// No kernel calls: tests/pad_ufs_reset.cpp runs it against a made-up controller.
#pragma once
#include <stdint.h>

namespace PadUfsReset {
struct Reg { uint16_t offset; uint8_t value; };
// PHY at 0x1d80000. Rate A, gear 5, one lane; the changes for the others follow it.
constexpr Reg kPhyTable[] = {
    { 0x0404, 0x01 }, { 0x0110, 0xd9 }, { 0x0174, 0x16 }, { 0x003c, 0x11 }, { 0x009c, 0x00 }, { 0x0120, 0x01 }, { 0x00f4, 0x1f },
    { 0x00f8, 0x1f }, { 0x00fc, 0x0a }, { 0x0100, 0x17 }, { 0x0140, 0x04 }, { 0x0148, 0x00 }, { 0x0088, 0x41 }, { 0x0070, 0x06 },
    { 0x0074, 0x18 }, { 0x0078, 0x14 }, { 0x0080, 0x7f }, { 0x0084, 0x06 }, { 0x0028, 0x4c }, { 0x0010, 0x06 }, { 0x0014, 0x18 },
    { 0x0018, 0x14 }, { 0x0020, 0x99 }, { 0x0024, 0x07 }, { 0x107c, 0x01 }, { 0x1030, 0x07 }, { 0x1034, 0x0e }, { 0x12d4, 0x0c },
    { 0x12dc, 0x0c }, { 0x12f0, 0x04 }, { 0x13bc, 0x14 }, { 0x12f4, 0x07 }, { 0x13c4, 0x0e }, { 0x1254, 0x02 }, { 0x1210, 0x1c },
    { 0x1224, 0x06 }, { 0x1378, 0x3e }, { 0x13ac, 0x0f }, { 0x1408, 0xce }, { 0x140c, 0xce }, { 0x1410, 0x18 }, { 0x1414, 0x1a },
    { 0x1418, 0x0f }, { 0x1420, 0x60 }, { 0x1438, 0x9e }, { 0x1444, 0x60 }, { 0x145c, 0x9e }, { 0x1460, 0x0e }, { 0x1464, 0x36 },
    { 0x1470, 0x02 }, { 0x1474, 0x1b }, { 0x1478, 0x1b }, { 0x147c, 0x20 }, { 0x1480, 0xb9 }, { 0x1484, 0x5d }, { 0x1228, 0x1f },
    { 0x1258, 0x94 }, { 0x12c4, 0xfa }, { 0x14f8, 0x30 }, { 0x187c, 0x01 }, { 0x1830, 0x07 }, { 0x1834, 0x0e }, { 0x1ad4, 0x0c },
    { 0x1adc, 0x0c }, { 0x1af0, 0x04 }, { 0x1bbc, 0x14 }, { 0x1af4, 0x07 }, { 0x1bc4, 0x0e }, { 0x1a54, 0x02 }, { 0x1a10, 0x1c },
    { 0x1a24, 0x06 }, { 0x1b78, 0x3e }, { 0x1bac, 0x0f }, { 0x1c08, 0xce }, { 0x1c0c, 0xce }, { 0x1c10, 0x18 }, { 0x1c14, 0x1a },
    { 0x1c18, 0x0f }, { 0x1c20, 0x60 }, { 0x1c38, 0x9e }, { 0x1c44, 0x60 }, { 0x1c5c, 0x9e }, { 0x1c60, 0x0e }, { 0x1c64, 0x36 },
    { 0x1c70, 0x02 }, { 0x1c74, 0x1b }, { 0x1c78, 0x1b }, { 0x1c7c, 0x20 }, { 0x1c80, 0xb9 }, { 0x1c84, 0x5d }, { 0x1a28, 0x1f },
    { 0x1a58, 0x94 }, { 0x1ac4, 0xfa }, { 0x1cf8, 0x30 }, { 0x05fc, 0x00 }, { 0x05f4, 0x43 }, { 0x0420, 0xc0 }, { 0x042c, 0x33 },
    { 0x0474, 0x05 }, { 0x04bc, 0x05 }, { 0x0430, 0x0f }, { 0x058c, 0x68 }, { 0x052c, 0x4d }, { 0x0620, 0x9e }, { 0x062c, 0x0f },
    { 0x0640, 0x0e }, { 0x0644, 0x12 }, { 0x0648, 0x15 }, { 0x064c, 0x19 },
};
constexpr Reg kPhyGear4[] = { { 0x0474, 0x04 }, { 0x04bc, 0x04 } }, kPhyLane2[] = { { 0x05fc, 0x02 } }, kPhyRateB[] = { { 0x0140, 0x04 }, { 0x0420, 0xc1 } };
constexpr unsigned kPhyStart = 0x400, kPhyHold = 0x408, kPhyReady = 0x5a8;

constexpr unsigned kAhit = 0x18, kStatus = 0x20, kEnable = 0x24, kHost = 0x30, kControl = 0x34, kUic = 0x90;
constexpr unsigned kCoreMhz = 0xc0, kCfg0 = 0xd8, kCfg1 = 0xdc, kCfg2 = 0xe0, kVersion = 0xe4, kAh8Cfg = 0xfc;
constexpr uint32_t kCfg1Unipro = 1u, kCfg1PhyReset = 2u, kCfg1RefClock = 1u << 26;
constexpr uint32_t kUicDone = 1u << 10, kPowerDone = 1u << 4, kFatal = 0x71880u;

enum Command : uint32_t { Get = 1, Set = 2, PeerGet = 3, PeerSet = 4, LinkStart = 0x16 };
enum Step : uint32_t { Fine, NoSnapshot, PhyReady, Crypto, ControllerStart, LaneIdle, Attributes, Link, Lanes, Queues, DeviceNop, DeviceInit, Speed, SpeedCheck, UnitReady };
constexpr const char *kStepNames[] = { "ok", "no snapshot", "PHY ready", "encryption", "controller start", "lanes idle", "attributes", "link start", "lanes", "queues",
                                       "NOP", "device start", "speed change", "speed check", "unit ready" };

struct Attribute { uint16_t id; bool peer, needed; };
// Before the link starts: core clock cycles, clock gating. After it: how long the lanes sleep and take to wake, on both sides.
constexpr Attribute kBefore[] = { { 0xd002, false, true }, { 0x9007, false, true }, { 0xa00b, false, false }, { 0x9004, false, false } };
constexpr Attribute kAfter[] = { { 0x15a8, false, true }, { 0x15a7, false, true }, { 0x15a8, true, false }, { 0x15a7, true, false } };
// Gear, lanes (receive, transmit), rate series.
constexpr Attribute kSpeed[] = { { 0x1583, false, true }, { 0x1568, false, true }, { 0x1580, false, true }, { 0x1560, false, true }, { 0x156a, false, true } };
template <class T, unsigned N> constexpr unsigned count(const T (&)[N]) { return N; }

struct Snapshot {
    bool complete = false;
    uint32_t coreMhz = 0, cfg0 = 0, cfg1 = 0, cfg2 = 0, ah8Cfg = 0, ahit = 0, control = 0, version = 0, power = 0, missing = 0;
    uint32_t before[count(kBefore)] = {}, after[count(kAfter)] = {}, speed[count(kSpeed)] = {};
    uint32_t beforeHave = 0, afterHave = 0;
    uint32_t phyOther = 0, phyFirst = 0;    // PHY registers that differ from the stock table, the first of them with its value above bit 16
    uint32_t gear() const { return speed[0] < speed[1] ? speed[0] : speed[1]; }
    uint32_t lanes() const { return speed[2] < speed[3] ? speed[2] : speed[3]; }
    uint32_t rate() const { return speed[4]; }
};

// Port: hc(offset), hc(offset, value), phy(offset), phy(offset, value), core(asserted), device(asserted), wait(us), quiet()  no interrupts
//       crypto()  the encryption unit and its keys, before the controller starts; queues()  request list, queues and interrupt;
//       nop(), deviceInit(), unitReady()  commands to the device
template <class Port> struct Machine {
    Port &p;
    Snapshot snap;
    Step failed = Fine;
    uint32_t code = 0;          // result of the last UIC command, 0x100 without an answer
    explicit constexpr Machine(Port &port) : p(port) {}

    bool until(unsigned offset, uint32_t mask, uint32_t want, uint32_t limitUs, uint32_t stepUs) {
        for (uint32_t spent = 0;; spent += stepUs) {
            if ((p.hc(offset) & mask) == want) return true;
            if (spent >= limitUs) return false;
            p.wait(stepUs);
        }
    }

    bool uic(uint32_t opcode, uint32_t attribute = 0, uint32_t in = 0, uint32_t *out = nullptr) {
        code = 0x100;
        if (!until(kHost, 1u << 3, 1u << 3, 500000, 10)) return false;
        p.hc(kStatus, kUicDone);
        p.hc(kUic + 4, attribute << 16);
        p.hc(kUic + 8, 0);
        p.hc(kUic + 12, in);
        p.hc(kUic, opcode);
        if (!until(kStatus, kUicDone, kUicDone, 500000, 10)) return false;
        code = p.hc(kUic + 8) & 0xff;
        if (out) *out = p.hc(kUic + 12);
        p.hc(kStatus, kUicDone);
        return !code;
    }

    uint32_t phyWanted(const Reg &r) const {
        uint32_t v = r.value;
        if (snap.gear() <= 4) for (const Reg &c : kPhyGear4) if (c.offset == r.offset) v = c.value;
        if (snap.lanes() == 2) for (const Reg &c : kPhyLane2) if (c.offset == r.offset) v = c.value;
        if (snap.rate() == 2) for (const Reg &c : kPhyRateB) if (c.offset == r.offset) v = c.value;
        return v;
    }

    // Reads only. The link must be up and the caller must keep other UIC commands away.
    bool take() {
        Snapshot s;
        const auto list = [&](const Attribute *a, unsigned n, uint32_t *to, uint32_t *have) {
            for (unsigned i = 0; i < n; ++i) {
                if (uic(a[i].peer ? PeerGet : Get, a[i].id, 0, to + i)) { if (have) *have |= 1u << i; }
                else if (a[i].needed) { ++s.missing; }
            }
        };
        list(kBefore, count(kBefore), s.before, &s.beforeHave);
        list(kAfter, count(kAfter), s.after, &s.afterHave);
        list(kSpeed, count(kSpeed), s.speed, nullptr);
        if (!uic(Get, 0x1571, 0, &s.power)) ++s.missing;
        s.coreMhz = p.hc(kCoreMhz); s.cfg0 = p.hc(kCfg0); s.cfg1 = p.hc(kCfg1); s.cfg2 = p.hc(kCfg2); s.ah8Cfg = p.hc(kAh8Cfg);
        s.ahit = p.hc(kAhit); s.control = p.hc(kControl); s.version = p.hc(kVersion);
        s.complete = !s.missing && (s.control & 1) && s.coreMhz && s.gear() >= 1 && s.gear() <= 5 && s.speed[0] == s.speed[1] &&
                     (s.lanes() == 1 || s.lanes() == 2) && s.speed[2] == s.speed[3] && (s.rate() == 1 || s.rate() == 2) && s.power == 0x11;
        snap = s;
        for (const Reg &r : kPhyTable) {
            const uint32_t v = p.phy(r.offset) & 0xff;
            if (v == phyWanted(r)) continue;
            if (!snap.phyOther++) snap.phyFirst = v << 16 | r.offset;
        }
        return snap.complete;
    }

    bool phyStart() {
        p.hc(kCfg1, p.hc(kCfg1) | kCfg1PhyReset);
        (void) p.hc(kCfg1);
        p.wait(1000);
        p.phy(kPhyHold, 1);
        for (const Reg &r : kPhyTable) p.phy(r.offset, r.value);
        if (snap.gear() <= 4) for (const Reg &r : kPhyGear4) p.phy(r.offset, r.value);
        if (snap.lanes() == 2) for (const Reg &r : kPhyLane2) p.phy(r.offset, r.value);
        if (snap.rate() == 2) for (const Reg &r : kPhyRateB) p.phy(r.offset, r.value);
        p.phy(kPhyHold, 0);
        p.hc(kCfg1, p.hc(kCfg1) & ~kCfg1PhyReset);
        (void) p.hc(kCfg1);
        p.wait(1000);
        p.phy(kPhyStart, p.phy(kPhyStart) | 1);
        for (uint32_t spent = 0; !(p.phy(kPhyReady) & 1); spent += 10) {
            if (spent >= 1000000) return false;
            p.wait(10);
        }
        return true;
    }

    bool restore(const Attribute *a, unsigned n, const uint32_t *from, uint32_t have) {
        for (unsigned i = 0; i < n; ++i)
            if ((have >> i & 1) && !uic(a[i].peer ? PeerSet : Set, a[i].id, from[i]) && a[i].needed) return false;
        return true;
    }

    Step controller() {
        if (!phyStart()) return PhyReady;
        p.hc(kCfg1, (snap.cfg1 | kCfg1Unipro) & ~kCfg1PhyReset);
        if (snap.version >> 28 >= 5) p.hc(kCfg0, p.hc(kCfg0) & ~0x21u);
        if (!p.crypto()) return Crypto;
        p.hc(kControl, snap.control & 3);
        p.wait(100);
        if (!until(kControl, 1, 1, 50000, 1000)) return ControllerStart;
        // The transmitter of lane 0 has to be in HIBERN8 (state 1) before the link starts.
        for (uint32_t spent = 0, state = 0; !(uic(Get, 0x0041, 0, &state) && state == 1); spent += 100) {
            if (spent >= 100000 || code == 0x100) return LaneIdle;
            p.wait(100);
        }
        p.hc(kCfg2, snap.cfg2);
        p.hc(kAh8Cfg, snap.ah8Cfg);
        p.hc(kCoreMhz, snap.coreMhz);
        if (!restore(kBefore, count(kBefore), snap.before, snap.beforeHave) || !uic(Set, 0x155e, 0)) return Attributes;
        return Fine;
    }

    Step speed() {
        if (!restore(kAfter, count(kAfter), snap.after, snap.afterHave)) return Attributes;
        p.hc(kCfg1, p.hc(kCfg1) | kCfg1RefClock);
        p.wait(50);
        const struct { uint16_t id; uint32_t value; } list[] = {
            { 0x15d4, snap.gear() >= 4 ? 1u : 3u },                         // adapt: at first, or none
            { 0x1583, snap.speed[0] }, { 0x1580, snap.speed[2] }, { 0x1584, 1 }, { 0x1568, snap.speed[1] }, { 0x1560, snap.speed[3] }, { 0x1569, 1 }, { 0x156a, snap.rate() },
            { 0x15b0, 8191 }, { 0x15b1, 65535 }, { 0x15b2, 32767 }, { 0x15b3, 8191 }, { 0x15b4, 65535 }, { 0x15b5, 32767 },
            { 0xd041, 8191 }, { 0xd042, 65535 }, { 0xd043, 32767 } };
        // A refused value does not stop the stock kernel either. What counts is read back below.
        for (const auto &a : list) if (!uic(Set, a.id, a.value) && code == 0x100) return Speed;
        p.hc(kStatus, kPowerDone);
        if (!uic(Set, 0x1571, 0x11) || !until(kStatus, kPowerDone, kPowerDone, 500000, 10)) return Speed;
        const uint32_t result = p.hc(kHost) >> 8 & 7;
        p.hc(kStatus, kPowerDone);
        if (result != 1) return Speed;
        for (unsigned i = 0; i < count(kSpeed); ++i) {
            uint32_t now = 0;
            if (!uic(Get, kSpeed[i].id, 0, &now) || now != snap.speed[i]) return SpeedCheck;
        }
        return Fine;
    }

    // One try. resetDevice: also pull the reset line of the storage chip, as the stock kernel does every time.
    Step once(bool resetDevice) {
        if (!snap.complete) return NoSnapshot;
        p.quiet();
        p.hc(kEnable, 0);
        p.hc(kControl, 0);
        (void) until(kControl, 1, 0, 10000, 1000);      // the stock kernel goes on as well
        p.core(true);
        p.wait(200);
        p.core(false);
        p.wait(1000);
        if (resetDevice) { p.device(true); p.wait(10); p.device(false); p.wait(10); }
        bool linked = false;
        for (unsigned tries = 0; tries < 3 && !linked; ++tries) {
            if (tries) { p.hc(kControl, 0); (void) until(kControl, 1, 0, 10000, 1000); }
            if (const Step s = controller()) return s;
            linked = uic(LinkStart);
        }
        if (!linked || !(p.hc(kHost) & 1)) return Link;
        uint32_t tx = 0, rx = 0;
        if (!uic(Get, 0x1561, 0, &tx) || !uic(Get, 0x1581, 0, &rx) || tx != snap.speed[3] || rx != snap.speed[2]) return Lanes;
        for (unsigned offset = 0x38; offset <= 0x48; offset += 4) (void) p.hc(offset);     // old error codes: reading clears them
        p.hc(kStatus, 0xffffffffu);
        if (!p.queues()) return Queues;
        if (!p.nop()) return DeviceNop;
        if (!p.deviceInit()) return DeviceInit;
        if (const Step s = speed()) return s;
        if (!p.unitReady()) return UnitReady;
        p.hc(kAhit, snap.ahit);
        return p.hc(kStatus) & kFatal ? SpeedCheck : Fine;
    }

    // Up to five tries, like ufshcd_reset_and_restore.
    bool run(bool resetDevice, uint32_t *tries) {
        for (*tries = 1;; ++*tries) {
            failed = once(resetDevice);
            if (failed == Fine) return true;
            if (failed == NoSnapshot || *tries >= 5) return false;
        }
    }
};

// What must not get lost with a reset. A write is safe once a SYNCHRONIZE CACHE that was sent after its end has succeeded, or with FUA.
// While there are others the reset line of the storage chip stays alone: nothing in the stock firmware says that its cache survives that.
struct Unsaved {
    uint64_t done = 0, saved = 0;       // writes that ended, and how many of them were there when the last good flush was sent
    volatile bool lost = false;         // the storage chip was reset while there were others: they may be gone, and nobody can write them again
    void wrote() { __atomic_add_fetch(&done, 1, __ATOMIC_ACQ_REL); }
    uint64_t mark() const { return __atomic_load_n(&done, __ATOMIC_ACQUIRE); }
    void flushed(uint64_t marked) {
        uint64_t old = __atomic_load_n(&saved, __ATOMIC_RELAXED);
        while (marked > old && !__atomic_compare_exchange_n(&saved, &old, marked, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {}
    }
    void lose() { if (any()) __atomic_store_n(&lost, true, __ATOMIC_RELEASE); }
    bool any() const { return __atomic_load_n(&done, __ATOMIC_ACQUIRE) != __atomic_load_n(&saved, __ATOMIC_ACQUIRE); }
};

// More than three resets within a minute do not help: the storage is then stopped as it was without this file.
struct Limit {
    uint64_t at[3] = {};
    bool allow(uint64_t nowMs) {
        if (at[0] && nowMs - at[0] < 60000) return false;
        at[0] = at[1]; at[1] = at[2]; at[2] = nowMs ? nowMs : 1;
        return true;
    }
};
} // namespace PadUfsReset
