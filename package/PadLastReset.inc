// SPDX-License-Identifier: BSD-2-Clause-Patent
// hw.opd2404_last_reset: why the tablet started again. Two sources, read once at the start by the boot trace thread:
//   - the power chip's own log (PadPowerLog.h), which tells a held power key, a watchdog, a restart and a power fault apart;
//   - the panic text of the last session in the trace area. It is marked as read (PADBTPAN -> PADBTPA0), so it is reported by one start only.
#include "PadPowerLog.h"

static char padLastResetText[3584];
static uint32_t padLastResetReady;

// 0 or the step that failed.
static int padReadPowerLog(PadPowerLog &log)
{
    auto coreMap = padMapA750Mmio(0x0c400000ULL, 0x3000u);
    auto cnfgMap = padMapA750Mmio(0x0c42d000ULL, 0x4000u);
    if (!coreMap || !cnfgMap) return 1;
    const auto *core = reinterpret_cast<const volatile uint32_t *>(coreMap->getVirtualAddress());
    const auto *cnfg = reinterpret_cast<const volatile uint32_t *>(cnfgMap->getVirtualAddress());
    const uint32_t version = core[0], count = core[1] & 0x7ffu;
    if (version < 0x70000000u || version >= 0x80000000u || !count || count > 1024u) return 2;
    int apid[kPadPowerLogBlocks] = {-1, -1};
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t map = core[(0x2000u + 4u * i) / 4u], block = ((map >> 8) & 0xfffu) - 0x074u;
        if (!map || block >= kPadPowerLogBlocks) continue;
        if (apid[block] < 0 || (cnfg[i] & 7u) == 0) apid[block] = static_cast<int>(i);
    }
    if (apid[0] < 0) return 3;
    auto observer = padMapA750Mmio(0x0c440000ULL, (0x20u * count + 0xfffu) & ~0xfffu, true);
    if (!observer) return 4;
    auto *channels = reinterpret_cast<volatile uint32_t *>(observer->getVirtualAddress());
    const auto read = [&](unsigned block, unsigned reg, uint8_t &value) {
        volatile uint32_t *ch = channels + 0x20u / 4u * static_cast<unsigned>(apid[block]);
        ch[0] = (1u << 27) | (reg << 4);        // read one byte, as padPmicSpmiRead8Raw
        __asm__ volatile("dsb sy" ::: "memory");
        if (!padPmicSpmiWait(ch)) return false;
        value = static_cast<uint8_t>(ch[6]);
        return true;
    };
    if (!read(0, kPadPowerLogCount, log.blocks) || !read(0, kPadPowerLogEnd, log.end) || !read(0, kPadPowerLogEndBlock, log.endBlock)) return 5;
    if (!padPowerLogValid(log)) return 0;       // the text says what was read
    if (log.blocks && apid[1] < 0) return 6;
    for (unsigned i = 0; i < (log.blocks + 1u) * kPadPowerLogBytes; ++i)
        if (!read(i / kPadPowerLogBytes, kPadPowerLogFirst + i % kPadPowerLogBytes, log.ring[i])) return 7;
    return 0;
}

static void padReadLastReset(void)
{
    auto &text = padLastResetText;
    size_t used = 0;
    static PadPowerLog log;
    if (const int step = padReadPowerLog(log)) {
        used += snprintf(text, sizeof(text), "power chip: no log, step %d\n", step);
    } else {
        padPowerLogText(log, 6, text, 1024);
        used = strnlen(text, sizeof(text));
        used += snprintf(text + used, sizeof(text) - used, "log %02x %02x %02x ", log.blocks, log.end, log.endBlock);
        for (unsigned i = 0; padPowerLogValid(log) && i < (log.blocks + 1u) * kPadPowerLogBytes; ++i)
            used += snprintf(text + used, sizeof(text) - used, "%02x", log.ring[i]);
        used += snprintf(text + used, sizeof(text) - used, "\n");
    }

    auto *record = static_cast<PadBootTraceSample *>(IOMallocZero(sizeof(PadBootTraceSample)));
    const uint64_t sector = padTraceFirst + kPadPanicSector;
    const char *panic = "panic: could not read the record\n";
    if (record && padTraceFirst && hostRead4k(0, sector, 1, record) == kIOReturnSuccess) {
        panic = "panic: none\n";
        if (!memcmp(record->magic, "PADBTPAN", sizeof(record->magic)) &&
            record->token == __atomic_load_n(&padTraceToken, __ATOMIC_ACQUIRE)) {
            record->text[sizeof(record->text) - 1] = 0;
            used += snprintf(text + used, sizeof(text) - used, "panic: %s\n", record->text);
            panic = nullptr;
            // A panic of this session may have written its own record by now: leave that one alone.
            record->magic[7] = '0';
            if (__atomic_load_n(&padPanicStarted, __ATOMIC_ACQUIRE) ||
                hostWrite4k(0, sector, 1, record, false) != kIOReturnSuccess) panic = "panic record not marked as read\n";
        }
    }
    if (panic && used < sizeof(text)) (void)snprintf(text + used, sizeof(text) - used, "%s", panic);
    if (record) IOFree(record, sizeof(*record));
    __atomic_store_n(&padLastResetReady, 1u, __ATOMIC_RELEASE);
}

extern "C" const char *opd2404_last_reset_text(void)
{
    return __atomic_load_n(&padLastResetReady, __ATOMIC_ACQUIRE) ? padLastResetText : nullptr;
}
