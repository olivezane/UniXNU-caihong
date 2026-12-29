// SPDX-License-Identifier: BSD-2-Clause-Patent
// The PCIe link of the Wi-Fi chip around a sleep: taken down when the chip is in M3, trained again afterwards. The chip keeps its supply
// (WLAN_EN stays high) and with it its firmware. Only in the AirDrop build and only with opd2404-wifi-sleep=3; the caller is
// PadWifiRuntime.cpp, which keeps everybody off the registers in between.
//
// The order is that of the stock drivers:
//   down  cnss2.ko cnss_pci_suspend_bus: bus master off, configuration saved, D3hot, link down
//         pci-msm-drv.ko msm_pcie_pm_suspend: PME_TURNOFF, wait for L23, CLKREQ# as a plain input; msm_pcie_disable: PERST#, PHY and PARF
//         off, clocks, power domains
//   up    pci-msm-drv.ko msm_pcie_pm_resume (padWifiTrain has the steps of msm_pcie_enable), cnss2.ko cnss_pci_resume_bus:
//         configuration back, bus master on. cnss_pci_set_link_up tries it four times, 500 ms longer apart each time.
// Not done: the RPMh votes of the supplies stay, and the vote for the bus bandwidth (there is none here).
#include "PadWifiLinkConfig.h"

static struct {
    PadPciConfig config;
    uintptr_t bank;                 // the chip's SMMU context
    uint32_t context[7];
    bool saved;
    unsigned downs, refused, ups, trials, restarts, failed, l23;
    uint32_t power[2];              // what the two power domains read after the last time down
} padWifiLink;

// What the chip's DMA goes through: control, table, format, attributes and the stream's entry. Read only: the SMMU keeps its power.
static bool padWifiContext(uint32_t (&out)[7])
{
    const uintptr_t cb = gExtraCb, smmu = gExtraSmmu;
    if (!cb || !smmu || !(native_ufs_extra_stream & 0x80000000u)) return false;
    const unsigned slot = native_ufs_extra_stream & 0xffffu;
    const uint32_t now[] = {read32(cb, 0), read32(cb, 0x20), read32(cb, 0x24), read32(cb, 0x30), read32(cb, 0x38),
                            read32(smmu, 0x800 + 4 * slot), read32(smmu, 0xc00 + 4 * slot)};
    memcpy(out, now, sizeof(now));
    return (now[0] & 0x61) == 0x61;
}

// Running firmware (BHI execution environment 2) with its host interface in M3 (MHISTATUS bits 15:8).
static bool padWifiInM3(uintptr_t registers)
{
    const uint32_t bhi = read32(registers, 0x28);
    if (!bhi || (bhi & 3) || bhi > 0x20000 - 0x40 || read32(registers, bhi + 0x28) != 2) return false;
    const uint32_t status = read32(registers, 0x48);
    return status != UINT32_MAX && ((status >> 8) & 0xff) == 5;     // MHI_STATE_M3
}

// The controller without clocks and power. Also after a training that failed, as msm_pcie_enable does.
static void padWifiLinkOff()
{
    auto pins = padMapA750Mmio(0x0f15e000, 0x3000, true);
    auto gcc = padMapA750Mmio(0x00100000, 0x70000, true);
    auto ref = padMapA750Mmio(0x01ff1000, 0x1000, true);
    auto parf = padMapA750Mmio(0x1c00000, 0x3000, true);
    auto phy = padMapA750Mmio(0x1c06000, 0x2000, true);
    if (!pins || !gcc || !ref || !parf || !phy) return;
    const auto p = pins->getVirtualAddress(), g = gcc->getVirtualAddress();
    padWifiBits(p, 0x1000, 0x3ff, 3);                   // GPIO95: pcie0_clkreq_sleep, an input with pull-up
    padWifiBits(p, 4, 2, 0);                            // GPIO94: PERST#
    // Both register blocks answer only with power and with the clocks padWifiTrain waits for (bit 31: halted).
    const bool lit = (read32(g, 0x6b004) & read32(g, 0x6c000) & (1u << 31)) &&
                     !((read32(g, 0x6b020) | read32(g, 0x6b02c) | read32(g, 0x6b038) | read32(g, 0x6b03c)) & (1u << 31));
    if (lit) {
        write32(phy->getVirtualAddress(), 0x240, 0);    // qcom,phy-power-down-offset
        __asm__ volatile("dsb sy" ::: "memory");
        padWifiBits(parf->getVirtualAddress(), 0x40, 1, 1);
        padWifiBits(parf->getVirtualAddress(), 0x2c4, 1, 1);
    }
    constexpr uint32_t pipe = 1u << 4;
    auto *votes = reinterpret_cast<volatile uint32_t *>(g + 0x52008);
    (void)padUpdateQupSerialVotes(votes, 0x7f & ~pipe, 0);
    padWifiBits(g, 0x52000, (1u << 12) | (1u << 19) | (1u << 22), 0);
    padWifiBits(ref->getVirtualAddress(), 0x100, 1, 0);
    padWifiBits(g, 0x6b070, 3, 2);                      // the pipe clock's source back to XO
    // Stock gives up the domains through this vote (qcom,collapse-vote, bits 0 and 3). It never touches the domains' own collapse bits:
    // padWifiTrain clears them, so they get back what they were at the start.
    if (padWifiPcie.stage) {
        padWifiBits(g, 0x6b004, 1, padWifiPcie.corePower & 1);
        padWifiBits(g, 0x6c000, 1, padWifiPcie.phyPower & 1);
    }
    padWifiBits(g, 0x5214c, 9, 9);
    (void)padUpdateQupSerialVotes(votes, pipe, 0);
    (void)padWifiWait(g, 0x6b004, 1u << 31, 0, 500);
    (void)padWifiWait(g, 0x6c000, 1u << 31, 0, 500);
    padWifiLink.power[0] = read32(g, 0x6b004);
    padWifiLink.power[1] = read32(g, 0x6c000);
}

// 0: the link is down. Negative: nothing was changed, the link runs on.
extern "C" int opd2404_wifi_link_suspend(void)
{
    auto &l = padWifiLink;
    auto refuse = [](int why) { ++padWifiLink.refused; IOLog("OPD2404 WiFi link: stays up (%d)\n", why); return why; };
    if (!__atomic_load_n(&padWifiPowerReady, __ATOMIC_ACQUIRE) || padWifiPower.step != 18 || !opd2404_wifi_link_powered()) return refuse(-1);
    auto dbi = padMapA750Mmio(0x60000000, 0x1000, true);
    auto cfg = padMapA750Mmio(0x60100000, 0x1000, true);
    auto bar = padMapA750Mmio(0x60400000, 0x20000);
    auto parf = padMapA750Mmio(0x1c00000, 0x3000, true);
    if (!dbi || !cfg || !bar || !parf) return refuse(-2);
    const auto d = dbi->getVirtualAddress(), c = cfg->getVirtualAddress(), m = bar->getVirtualAddress(), f = parf->getVirtualAddress();
    if (!(read32(d, 0x80) & (1u << 29)) || read32(c, 0) != 0x110717cb) return refuse(-3);     // msm_pcie_confirm_linkup
    if (!padWifiInM3(m)) return refuse(-4);
    if (!padWifiContext(l.context)) return refuse(-5);
    l.saved = padPciConfigSave(l.config, reinterpret_cast<volatile uint32_t *>(c));
    if (!l.saved) return refuse(-6);
    write32(c, 4, read32(c, 4) & 0xffff & ~4u);
    __asm__ volatile("dsb sy" ::: "memory");
    write32(c, l.config.pm + 4, (read32(c, l.config.pm + 4) & 0x7ffcu) | 3);                   // D3hot; PME_Status (bit 15) stays
    __asm__ volatile("dsb sy" ::: "memory");
    IOSleep(10);
    write32(d, 0xf24, 1u << 4);                         // ELBI: PME_TURNOFF
    __asm__ volatile("dsb sy" ::: "memory");
    l.l23 = 0;
    for (unsigned ms = 0; ms <= 100 && !l.l23; ms += 2) {
        if ((read32(f, 0x28) & 0x380) == 0x180) l.l23 = 1;
        else IOSleep(2);
    }
    padWifiLinkOff();                                   // stock goes on without the answer too
    ++l.downs;
    IOLog("OPD2404 WiFi link: down, l23=%u gdsc=%08x,%08x\n", l.l23, l.power[0], l.power[1]);
    return 0;
}

// The end of padWifiTrain for a chip a driver already works with. Step 18: ready.
static void padWifiReattach(uintptr_t root, uintptr_t parf, PadWifiPower &s, PadWifiTraining why)
{
    constexpr uint32_t bar = 0x60400000, bytes = 0x200000;
    const auto &l = padWifiLink;
    auto atu = padMapA750Mmio(0x60001000, 0x1000, true);
    auto cfg = padMapA750Mmio(0x60100000, 0x1000, true);
    auto registers = padMapA750Mmio(bar, 0x20000);
    if (!l.saved || !atu || !cfg || !registers) return;
    const auto a = atu->getVirtualAddress(), c = cfg->getVirtualAddress(), m = registers->getVirtualAddress();
    write32(root, 0x18, (read32(root, 0x18) & 0xff000000) | 0x00010100);
    if (!padWifiOutbound(a, 0, 0x60100000, 0x100000, 0x01000000, 4)) return;
    s.step = 10;
    for (unsigned i = 0; i < 40; ++i) {
        s.endpoint = read32(c, 0);
        if (s.endpoint == 0x110717cb) break;
        IOSleep(5);
    }
    if (s.endpoint != 0x110717cb || !padWifiOutbound(a, 1, bar, bytes, bar, 0)) return;
    write32(root, 0x20, ((bar + bytes - 1) & 0xfff00000) | (bar >> 16));
    write32(root, 4, (read32(root, 4) & 0xffff) | 6);
    s.step = 11;
    auto *config = reinterpret_cast<volatile uint32_t *>(c);
    if (!padPciConfigRestore(l.config, config)) return;     // without bus master
    s.bar = read32(c, 0x10);
    if ((s.bar & ~15u) != bar || (read32(c, 4) & 6) != 2) return;
    s.step = 12;
    bool ready = false;
    for (unsigned i = 0; i < 100 && !ready; ++i) {
        if (i) IOSleep(5);
        s.version = read32(m, 8);
        s.bhi = read32(m, 0x28);
        s.ee = s.bhi && !(s.bhi & 3) && s.bhi <= 0x20000 - 0x40 ? read32(m, s.bhi + 0x28) : UINT32_MAX;
        if (why == PadWifiTraining::Restart) ready = s.ee < 8;
        else if (s.ee < 8 && s.ee != 2) return;             // it answers, but its firmware is gone
        else ready = padWifiInM3(m);
    }
    if (!ready) return;
    s.step = 13;
    // The driver's rings and buffers must still be where the chip will look for them.
    uint32_t context[7];
    if (!padWifiContext(context) || memcmp(context, l.context, sizeof(context))) return;
    s.step = 17;
    if (!padWifiSidTable(s, parf)) return;
    write32(c, 4, (read32(c, 4) & 0xffff) | 4);
    __asm__ volatile("dsb sy" ::: "memory");
    if ((read32(c, 4) & 6) == 6) s.step = 18;
}

// 0: the chip is where it was, in M3. 1: it had to be switched off and on, the driver has to start its firmware again. Negative: no link,
// the controller is off again and this can be called once more.
extern "C" int opd2404_wifi_link_resume(void)
{
    auto &l = padWifiLink;
    if (!l.saved) return -1;
    PadWifiPower state = padWifiPower;
    auto train = [&](PadWifiTraining why) {
        ++l.trials; ++state.attempts;
        padWifiTrain(state, why);
        padWifiPower = state;
        if (state.step == 18) return true;
        IOLog("OPD2404 WiFi link: training %u failed at step=%u clocks=%x phy=%x ltssm=%x ep=%08x bhi=%x ee=%x\n", state.attempts,
              state.step, state.clocks, state.phy, state.ltssm, state.endpoint, state.bhi, state.ee);
        padWifiLinkOff();
        return false;
    };
    for (unsigned i = 0; i < 4; ++i) {
        if (i) IOSleep(500 * i);
        if (train(PadWifiTraining::Resume)) { ++l.ups; IOLog("OPD2404 WiFi link: up again after %u tries\n", i + 1); return 0; }
        if (state.step == 13) { ++l.failed; return -1; }    // the chip's way to the memory is gone: nothing here brings it back
        if (state.step == 12 && state.ee < 8) break;        // the chip answers, but not from M3: training again does not change that
    }
    for (unsigned i = 0; i < 3; ++i) {
        if (train(PadWifiTraining::Restart)) { ++l.restarts; IOLog("OPD2404 WiFi link: up again, the chip was restarted\n"); return 1; }
    }
    ++l.failed;
    return -1;
}

static unsigned padReportWifiLink(char *text, size_t room)
{
    const auto &l = padWifiLink;
    if (!l.downs && !l.refused) return 0;
    const int n = snprintf(text, room,
        "OPD2404 WiFi link: down=%u refused=%u l23=%u gdsc=%08x,%08x up=%u restarted=%u failed=%u trainings=%u words=%u\n",
        l.downs, l.refused, l.l23, l.power[0], l.power[1], l.ups, l.restarts, l.failed, l.trials, l.config.count);
    return n > 0 && static_cast<size_t>(n) < room ? static_cast<unsigned>(n) : 0;
}
