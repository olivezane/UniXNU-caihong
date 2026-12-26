// SPDX-License-Identifier: BSD-2-Clause-Patent
// Parks the UFS link (UniPro hibernate) before the deepest standby takes the main supply away, and wakes it afterwards. The order is
// that of Linux ufshcd (ufshcd_uic_hibern8_enter/_exit) and of the stock ufs_qcom.ko: automatic hibernate off, DME_HIBERNATE_ENTER,
// both completions, then the power mode answer. The device itself stays powered and active. No kernel calls:
// tests/pad_ufs_hibern8.cpp runs it against made-up registers.
#pragma once
#include <stdint.h>

namespace PadHibern8 {
constexpr uint32_t kAhit = 0x18, kStatus = 0x20, kEnable = 0x24, kHost = 0x30, kDoorbell = 0x58, kUicCommand = 0x90;
constexpr uint32_t kListBase = 0x50, kMemoryConfig = 0x300;
constexpr uint32_t kUicDone = 1u << 10, kEntered = 1u << 6, kLeft = 1u << 5, kPowerMode = 1u << 4;
constexpr uint32_t kUicBits = kUicDone | kEntered | kLeft | kPowerMode;
constexpr uint32_t kErrors = 1u << 11 | 1u << 16 | 1u << 17 | 1u << 18;   // device, host, bus, crypto. Not bit 2: old link events stay in it
constexpr uint32_t kDevicePresent = 1u, kUicReady = 1u << 3;
constexpr uint32_t kEnter = 0x17, kExit = 0x18, kPowerLocal = 1;
constexpr uint32_t kLimitUs = 20000;

enum : int32_t { kOk = 0, kBusy = 1, kNotReady = 2, kRefused = 3, kNoAnswer = 4, kPowerRefused = 5, kLost = 6, kMemory = 7 };

// Port: read(offset), write(offset, value), wait(us)
template <class Port> struct Link {
    Port &port;
    bool parked = false;
    uint32_t savedAhit = 0, savedList = 0, savedConfig = 0, savedEnable = 0;
    int32_t enterError = 0, exitError = 0;
    uint32_t enters = 0, exits = 0, refusals = 0, enterUs = 0, exitUs = 0, exitTries = 0, lastHost = 0, lastCode = 0, lastStatus = 0;

    explicit constexpr Link(Port &p) : port(p) {}

    bool until(uint32_t offset, uint32_t bits, uint32_t &spent) {
        for (;;) {
            if ((port.read(offset) & bits) == bits) return true;
            if (spent >= kLimitUs) return false;
            port.wait(10);
            spent += 10;
        }
    }

    int32_t command(uint32_t opcode, uint32_t finished, uint32_t &spent) {
        spent = 0;
        if (!until(kHost, kUicReady, spent)) return kNotReady;
        port.write(kStatus, kUicBits);          // write one to clear
        port.write(kUicCommand + 4, 0);
        port.write(kUicCommand + 8, 0);
        port.write(kUicCommand + 12, 0);
        port.write(kUicCommand, opcode);
        if (!until(kStatus, kUicDone, spent)) return kNoAnswer;
        lastCode = port.read(kUicCommand + 8) & 0xff;
        if (lastCode) { port.write(kStatus, kUicBits); return kRefused; }
        const bool answered = until(kStatus, finished, spent);
        lastHost = port.read(kHost);
        port.write(kStatus, kUicBits);
        if (!answered) return kNoAnswer;
        return (lastHost >> 8 & 7) == kPowerLocal ? kOk : kPowerRefused;
    }

    // busy: commands the driver has not seen the end of. False leaves the link awake (or tries to wake it again): no deep standby then.
    bool park(uint32_t busy) {
        if (parked) return true;
        const uint32_t status = port.read(kStatus), host = port.read(kHost);
        lastHost = host;
        lastStatus = status;
        if (busy || port.read(kDoorbell) || (status & kUicDone)) { enterError = kBusy; ++refusals; return false; }
        if (!(host & kDevicePresent) || !(host & kUicReady) || (status & kErrors)) { enterError = kNotReady; ++refusals; return false; }
        savedAhit = port.read(kAhit);
        savedList = port.read(kListBase);
        savedConfig = port.read(kMemoryConfig);
        savedEnable = port.read(kEnable);
        if (savedAhit) port.write(kAhit, 0);
        enterError = command(kEnter, kEntered, enterUs);
        if (enterError == kOk) { ++enters; parked = true; return true; }
        ++refusals;
        // The link may be half asleep. Refused before anything happened means that it is not.
        if (enterError == kNotReady || enterError == kRefused) { if (savedAhit) port.write(kAhit, savedAhit); return false; }
        parked = true;
        wake();
        return false;
    }

    // True when commands can be sent again.
    bool wake() {
        if (!parked) return true;
        for (exitTries = 1; ; ++exitTries) {
            exitError = command(kExit, kLeft, exitUs);
            if (exitError == kOk || exitTries >= 3) break;
            port.wait(1000);
        }
        if (exitError != kOk) return false;     // stays parked: the next call tries again
        // Parked until everything is seen to be in order, so that a later call reports the loss too.
        if (!(port.read(kHost) & kDevicePresent)) { exitError = kLost; return false; }
        // The controller keeps these over the standby only when its supply did stay.
        if (port.read(kListBase) != savedList || port.read(kMemoryConfig) != savedConfig || port.read(kEnable) != savedEnable) {
            exitError = kMemory;
            return false;
        }
        parked = false;
        ++exits;
        if (savedAhit) port.write(kAhit, savedAhit);
        return true;
    }
};
} // namespace PadHibern8
