// SPDX-License-Identifier: BSD-2-Clause-Patent
// The power chip (PMK8550) keeps its own log of every start and stop: records of four bytes in a ring over two memory blocks, 0x7400 and
// 0x7500 (/soc/pmic-pon-log in this tablet's device tree). Only read, never written. Test: tests/pad_power_log.cpp.
// A restart forced with the power key cuts the power of the chip too: its log then begins anew with "power-was-gone" (seen on this tablet).
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifndef KERNEL
#include <stdio.h>
#endif

static constexpr unsigned kPadPowerLogBlocks = 2, kPadPowerLogFirst = 0x4b, kPadPowerLogBytes = 0xbf - 0x4b + 1;
static constexpr unsigned kPadPowerLogCount = 0x45, kPadPowerLogEnd = 0x46, kPadPowerLogEndBlock = 0x47;     // in the first block

struct PadPowerLog {
    uint8_t blocks, end, endBlock;                              // as read: number of blocks - 1, where the next record goes
    uint8_t ring[kPadPowerLogBlocks * kPadPowerLogBytes];       // the blocks one after the other
};
struct PadPowerRecord { uint8_t state, event; uint16_t data; };

static inline bool padPowerLogValid(const PadPowerLog &log)
{
    return log.blocks < kPadPowerLogBlocks && log.endBlock <= log.blocks && log.end >= kPadPowerLogFirst &&
        log.end < kPadPowerLogFirst + kPadPowerLogBytes;
}

static inline unsigned padPowerLogRecords(const PadPowerLog &log) { return (log.blocks + 1u) * kPadPowerLogBytes / 4; }

// age 0 is the newest record.
static inline PadPowerRecord padPowerLogRecord(const PadPowerLog &log, unsigned age)
{
    const unsigned size = (log.blocks + 1u) * kPadPowerLogBytes, end = log.endBlock * kPadPowerLogBytes + log.end - kPadPowerLogFirst;
    uint8_t raw[4];
    for (unsigned i = 0; i < 4; ++i) raw[i] = log.ring[(end + 2 * size - 4 * (age + 1) + i) % size];
    return {raw[0], raw[1], static_cast<uint16_t>(raw[2] << 8 | raw[3])};
}

static inline const char *padPowerOnName(uint16_t code)
{
    switch (code) {
    case 0x0084: return "software";
    case 0x0085: return "restart";
    case 0x0086: return "volume-key";
    case 0x0087: return "power-key";
    case 0x0621: return "clock-alarm";
    case 0x0640: return "short-power-loss";
    case 0x71c2: return "charger";                              // PM8550B
    default: return nullptr;
    }
}

static inline const char *padPowerOffName(uint16_t code)
{
    switch (code) {
    case 0x0080: return "power-key-held";
    case 0x0081: return "volume-key-held";
    case 0x0082: return "power-and-volume-key-held";
    case 0x0083: return "watchdog-of-the-power-chip";
    case 0x0084: return "processor";                            // PS_HOLD: a normal restart or shutdown, and the processor's own watchdog
    case 0x0085: return "command-to-the-power-chip";            // the kernel's emergency reset
    default: return nullptr;
    }
}

// Bit names of a fault word: low byte the first reason, high byte the second.
static inline const char *padPowerFaultName(unsigned bit)
{
    static const char *const names[16] = {"gp0", "gp1", "gp2", "gp3", "bandgap", "voltage-too-high", "voltage-too-low", "avdd",
        "8", "9", "pmic-rb", "fault-line", "fault-watchdog", "pbs-nack", "restart-pon", "too-hot"};
    return names[bit & 15];
}

#define PAD_POWER_ADD(...) do { if (used < cap) { const int n = snprintf(out + used, cap - used, __VA_ARGS__); if (n > 0) used += static_cast<size_t>(n); } } while (0)

// One line for each start in the log, the present one first: "off=REASON type=TYPE [fault=...] on=REASON". Returns the number of starts.
static inline unsigned padPowerLogText(const PadPowerLog &log, unsigned starts, char *out, size_t cap)
{
    size_t used = 0;
    if (!cap) return 0;
    out[0] = 0;
    if (!padPowerLogValid(log)) { PAD_POWER_ADD("unreadable count=%02x end=%02x:%02x\n", log.blocks, log.endBlock, log.end); return 0; }
    const unsigned records = padPowerLogRecords(log);
    unsigned found = 0, age = 0;
    while (age < records && padPowerLogRecord(log, age).event != 0x0e) ++age;       // 0x0e: this start is complete
    while (age < records && found < starts) {
        unsigned first = age + 1;
        while (first < records && padPowerLogRecord(log, first).event != 0x0e) ++first;
        // The ring may have lost the beginning of the oldest start.
        PAD_POWER_ADD("start -%u%s:", found, first < records ? "" : " (incomplete)");
        for (unsigned i = first; i-- > age;) {
            const PadPowerRecord r = padPowerLogRecord(log, i);
            const char *name;
            switch (r.event) {
            case 0x06:
                if ((name = padPowerOffName(r.data))) PAD_POWER_ADD(" off=%s", name); else PAD_POWER_ADD(" off=%04x", r.data);
                break;
            case 0x07: {
                const unsigned type = r.data & 0xff;
                if (type == 1 || type == 4 || type == 7) PAD_POWER_ADD(" type=%s", type == 1 ? "warm" : type == 4 ? "shutdown" : "hard");
                else PAD_POWER_ADD(" type=%02x", type);
                break;
            }
            case 0x01:
                if ((name = padPowerOnName(r.data))) PAD_POWER_ADD(" on=%s", name); else PAD_POWER_ADD(" on=%04x", r.data);
                break;
            case 0x0a: if (r.data & 0xff) PAD_POWER_ADD(" fault3=%02x", r.data & 0xff); break;
            case 0x0c: if (r.data) PAD_POWER_ADD(" full-reset=%04x%s", r.data, 
                r.data & 0x80 ? "(keys-held)" : r.data & 0x20 ? "(watchdog)" : r.data & 0xc000 ? "(power-was-gone)" : ""); break;
            case 0x20: if (r.data) PAD_POWER_ADD(" regulator-fault"); break;
            default:
                if ((r.event == 0x09 || (r.event >= 0x10 && r.event <= 0x1c)) && r.data) {
                    PAD_POWER_ADD(" fault%u=", r.event == 0x09 ? 0u : r.event - 0x0fu);
                    const char *comma = "";
                    for (unsigned bit = 0; bit < 16; ++bit)
                        if (r.data >> bit & 1) { PAD_POWER_ADD("%s%s", comma, padPowerFaultName(bit)); comma = ","; }
                }
            }
        }
        PAD_POWER_ADD("\n");
        ++found;
        age = first;
    }
    if (!found) PAD_POWER_ADD("no complete start in the log\n");
    return found;
}
#undef PAD_POWER_ADD
