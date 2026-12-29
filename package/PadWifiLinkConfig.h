// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The configuration of a PCIe function across a link that lost its power: what Linux's pci_save_state and pci_restore_state keep and a driver
// changes. The words are kept in the order in which they go back: the PCIe capability, latency tolerance, the header from the end to the
// start, then MSI with its enable bit last.
struct PadPciConfig {
    struct Word { uint16_t offset; uint32_t value; } words[32];
    unsigned count, pm;
    uint32_t command;
};

static inline bool padPciConfigSave(PadPciConfig &out, volatile uint32_t *cfg)
{
    out.count = out.pm = 0;
    unsigned pcie = 0, msi = 0, ltr = 0;
    if (cfg[0] == UINT32_MAX) return false;
    unsigned cap = cfg[0x34 / 4] & 0xfc;
    for (unsigned guard = 0; cap >= 0x40 && guard < 48; ++guard) {
        const uint32_t w = cfg[cap / 4];
        if ((w & 0xff) == 0x01) out.pm = cap;
        if ((w & 0xff) == 0x05) msi = cap;
        if ((w & 0xff) == 0x10) pcie = cap;
        cap = (w >> 8) & 0xfc;
    }
    unsigned ext = 0x100;
    for (unsigned guard = 0; ext >= 0x100 && guard < 96; ++guard) {
        const uint32_t w = cfg[ext / 4];
        if (!w || w == UINT32_MAX) break;
        if ((w & 0xffff) == 0x18) ltr = ext;
        ext = (w >> 20) & 0xffc;
    }
    if (!out.pm || !msi || !pcie || pcie > 0xc8 || msi > 0xec) return false;
    auto add = [&](unsigned offset, uint32_t mask) { out.words[out.count++] = {uint16_t(offset), cfg[offset / 4] & mask}; };
    // The upper halves are status bits that a written one would clear.
    static constexpr unsigned control16[] = {0x08, 0x10, 0x28, 0x30};           // device, link, device 2, link 2
    for (unsigned offset : control16) add(pcie + offset, 0xffff);
    if (ltr) add(ltr + 4, UINT32_MAX);
    static constexpr unsigned header[] = {0x3c, 0x30, 0x24, 0x20, 0x1c, 0x18, 0x14, 0x10, 0x0c};
    for (unsigned offset : header) add(offset, UINT32_MAX);
    out.command = cfg[1] & 0xffff;
    const uint32_t control = cfg[msi / 4];
    const unsigned body = 2 + ((control >> 23) & 1) + ((control >> 24) & 1);    // address, data; upper address; mask
    for (unsigned i = 1; i <= body; ++i) add(msi + 4 * i, UINT32_MAX);
    add(msi, UINT32_MAX);
    return true;
}

// Memory accesses on, bus master off: that is for the caller, once the way to the memory stands.
static inline bool padPciConfigRestore(const PadPciConfig &in, volatile uint32_t *cfg)
{
    if (!in.count) return false;
    for (unsigned i = 0; i < in.count; ++i) {
        const auto &w = in.words[i];
        cfg[w.offset / 4] = w.value;
        __asm__ volatile("dsb sy" ::: "memory");
        if (w.offset == 0x0c) cfg[1] = in.command & ~4u;      // the last word of the header
    }
    __asm__ volatile("dsb sy" ::: "memory");
    return (cfg[1] & 6) == 2;
}
