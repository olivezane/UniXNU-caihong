// What the stock firmware writes into the USB controller around the start of the host (17.0.0.101, dwc3-msm.ko and the kernel of boot.img).
// `core` is the window of the controller's global registers at 0xa60c000; it must reach 0xd024. Boot argument opd2404-usb-stock=0: as before.
#pragma once
#include <stdint.h>

constexpr uint32_t kPadDwcGctl         = 0x0110; // 0xc110
constexpr uint32_t kPadDwcGuctl1       = 0x011c; // 0xc11c
constexpr uint32_t kPadDwcGuctl        = 0x012c; // 0xc12c
constexpr uint32_t kPadDwcGusb2PhyCfg  = 0x0200; // 0xc200
constexpr uint32_t kPadDwcGusb3PipeCtl = 0x02c0; // 0xc2c0
constexpr uint32_t kPadDwcGuctl3       = 0x060c; // 0xc60c
constexpr uint32_t kPadDwcLluctl       = 0x1024; // 0xd024
constexpr uint32_t kPadDwcWindow       = 0x2000;

inline void padDwcSet(volatile uint32_t *core, uint32_t reg, uint32_t clear, uint32_t set) {
    core[reg / 4] = (core[reg / 4] & ~clear) | set;
}

// dwc3_core_init (+0x12a4): a DWC31 with maximum-speed "super-speed", as in live.dts, stays at 5 Gbit/s.
inline void padUsbForceGen1(volatile uint32_t *core) { padDwcSet(core, kPadDwcLluctl, 0, 1u << 10); }

// dwc3_core_init (+0xa14) clears DSBLCLKGTNG. live.dts has snps,disable-clk-gating, but this kernel does not know that property.
inline void padUsbClockGating(volatile uint32_t *core) { padDwcSet(core, kPadDwcGctl, 1u, 0); }

// dwc3_otg_start_host (0x7090), before the host driver starts. `after170a`: DWC31 with a version number above 0x31373029.
inline void padUsbHostStarting(volatile uint32_t *core, bool after170a) {
    padDwcSet(core, kPadDwcGusb2PhyCfg, 0, 1u << 8);    // +0x240, live.dts has no snps,dis_enblslpm_quirk
    padDwcSet(core, kPadDwcGuctl1, 0, 1u << 8);         // +0x260
    padDwcSet(core, kPadDwcGuctl, 0, 1u << 17);         // +0x2a8
    if (!after170a) return;
    padDwcSet(core, kPadDwcGuctl1, 7u << 21, 1u << 21); // +0x2f4
    padDwcSet(core, kPadDwcGuctl3, 0, 1u << 16);        // +0x320
}

// The same function when the host driver runs (+0x3e0), and when the host stops (+0x680).
inline void padUsbHostSuspendPhy(volatile uint32_t *core, bool on) {
    padDwcSet(core, kPadDwcGusb3PipeCtl, 1u << 17, on ? 1u << 17 : 0u);
}
