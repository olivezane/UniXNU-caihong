// SPDX-License-Identifier: BSD-2-Clause-Patent
// Full-duplex SPI mode 0 through the Qualcomm GPI DMA engine, for a serial engine whose FIFO interface
// is switched off by its firmware. No board addresses here, so that tests/pad_touch_gpi.cpp can run it.
// Register and descriptor facts: the stock msm_gpi, spi-msm-geni and gcc-pineapple modules of this tablet's
// 17.0.0.101 firmware, and the layouts studied in zorn's soc/sm8650/GpiSpi*.h (same licence).
#pragma once
#include <stdint.h>
#include <stddef.h>
extern "C" {
#include "GeniSpi.h"
}

namespace PadGpi {

struct Element { uint32_t w[4]; };
constexpr unsigned kChannelEntries = 64, kEventEntries = 128;

// One physically contiguous block. Every ring is aligned to its own size.
constexpr size_t kTxRing = 0, kRxRing = 0x400, kEventRing = 0x800, kOut = 0x4000, kIn = 0x14000;
constexpr size_t kPayload = 0x10000, kBlock = kIn + kPayload;

// Offsets from the first channel context of the interface (GPII).
enum : uint32_t {
    kTxContext = 0, kRxContext = 0x80, kEventContext = 0x1000, kTxBell = 0x2000, kRxBell = 0x2008,
    kEventBell = 0x2100, kChannelCommand = 0x3008, kEventCommand = 0x3010, kTypeMask = 0x3088,
    kChannelPending = 0x3090, kEventPending = 0x3094, kChannelMask = 0x3098, kEventMask = 0x309c,
    kChannelClear = 0x30a0, kEventClear = 0x30a4, kTransferMask = 0x30b8, kTransferClear = 0x30c0,
    kErrorStatus = 0x3100, kErrorEnable = 0x3108, kErrorClear = 0x3110, kFatalStatus = 0x3118,
    kFatalEnable = 0x3120, kFatalClear = 0x3128, kLineInterrupt = 0x3180,
};

enum Error : int {
    kOk = 0, kBadArgument = 1, kNotIdle = 2, kCommandTimeout = 3, kState = 4, kReadback = 5, kTimeout = 6,
    kEngineError = 7, kBadEvent = 8, kShort = 9, kSerialBusy = 10, kStopped = 11,
};

struct Clock { uint32_t source, divider, hz; };

// The serial engine picks one of the rates prepared in the clock generator's own table; read that table
// instead of assuming its order. cfg: divider in half steps (4:0), source (10:8), fraction switch (13:12).
inline uint32_t clockRate(uint32_t cfg, uint32_t m, uint32_t n)
{
    const uint32_t src = (cfg >> 8) & 7u, half = cfg & 31u;
    uint64_t hz = src == 0 ? 19200000u : src == 1 ? 600000000u : src == 6 ? 300000000u : 0u;
    if (half) hz = hz * 2 / (half + 1);
    if ((cfg >> 12) & 3u) {
        m &= 0xffffu;
        const uint32_t total = ((~n) & 0xffffu) + m;
        if (!m || !total || m > total) return 0;
        hz = hz * m / total;
    }
    return uint32_t(hz);
}

// read(offset) reads the clock's own registers, beginning at its command register.
template<class Read> Clock pickClock(Read read, uint32_t limit)
{
    Clock best{0, 0, 0};
    const bool table = read(0x14) & 1u;
    uint32_t last = 0;
    for (uint32_t i = 0; i < (table ? 8u : 1u); ++i) {
        const uint32_t hz = table ? clockRate(read(0x1c + 4 * i), read(0x5c + 4 * i), read(0x9c + 4 * i))
                                  : clockRate(read(4), read(8), read(12));
        if (!hz || hz <= last) break;   // prepared entries rise; the rest of the table is unused
        last = hz;
        const uint32_t divider = (hz + limit - 1) / limit;
        if (!divider || divider > 0xfffu || hz / divider <= best.hz) continue;
        best = {i, divider, hz / divider};
    }
    return best;
}

// Both streams of a transfer. The rings belong to the DMA engine, 0xb6 (gpi-dma@a00000 in the stock device tree; msm_gpi.ko
// gpi_alloc_ring 0x91ac). The data belong to the wrapper of the serial engines, 0xa3 (qupv3_1_geni_se@ac0000; spi-msm-geni.ko takes
// its parent device in spi_geni_probe 0xdbc and maps both buffers for it in spi_geni_prepare_message 0x21cc and 0x2234).
// The SMMU refuses every stream without an entry (bit 10 of its control register is set on this tablet).
constexpr uint32_t kStreams[2] = {0xb6, 0xa3};
struct Route { uint32_t bank, slot[2]; };

// Lets both streams reach memory by physical address, with one unused context bank and two unused slots of the SMMU at regs;
// nothing that exists is changed. The same steps as in PadFastRpc.cpp and PadCamera.cpp. step(number, value) before the writes.
template<class Read, class Write, class Step> bool attachStreams(Read read, Write write, Step step, Route &out)
{
    const uint32_t id0 = read(0x20), id1 = read(0x24), id2 = read(0x28);
    const uint32_t slots = id0 & 255u, banks = id1 & 255u, pages = 1u << (((id1 >> 28) & 7u) + 1u);
    if (!(id0 & (1u << 30)) || !(id2 & (1u << 12)) || (id1 >> 31) || !slots || slots > 128 || banks < 5 ||
        banks > 128 || (pages + banks) * 4096u > 0x100000u) return false;
    bool used[128]{};
    unsigned found = 0;
    Route route{banks, {0, 0}};
    for (uint32_t i = 0; i < slots; ++i) {
        const uint32_t match = read(0x800 + 4 * i);
        if (!(match & 0x80000000u)) { if (found < 2) route.slot[found++] = i; continue; }
        for (const uint32_t stream : kStreams)
            if (!((match ^ stream) & 0x7fffu & ~((match >> 16) & 0x7fffu))) return false;
        const uint32_t target = read(0xc00 + 4 * i);
        if (!((target >> 16) & 3u) && (target & 255u) < banks) used[target & 255u] = true;
    }
    for (uint32_t b = banks - 4; b >= 1; --b) {
        if (used[b] || (read((pages + b) * 4096u) & 1u) || read(0x1000 + 4 * b) || read(0x1800 + 4 * b)) continue;
        route.bank = b;
        break;
    }
    if (found < 2 || route.bank == banks) return false;
    step(14, route.bank << 16 | route.slot[1] << 8 | route.slot[0]);
    const auto set = [&](uint32_t at, uint32_t value) { write(at, value); return read(at) == value; };
    if (!set((pages + route.bank) * 4096u, 0) || !set(0x1800 + 4 * route.bank, 1) || !set(0x1000 + 4 * route.bank, 0x10000))
        return false;
    step(15, route.bank);
    for (unsigned n = 0; n < 2; ++n)
        if (!set(0xc00 + 4 * route.slot[n], route.bank) || !set(0x800 + 4 * route.slot[n], 0x80000000u | kStreams[n])) return false;
    step(16, read(0x48));
    out = route;
    return true;
}

// Port: gpi/setGpi, se/setSe (registers), publish(offset, bytes) and fetch(offset, bytes) on the block,
// micros(), wait(us), step(number, value) before each part of the first set-up. One thread at a time.
template<class Port> class Spi {
    Port &port_;
    uint8_t *block_ = nullptr;
    uint64_t physical_ = 0;
    unsigned tx_ = 0, rx_ = 0, event_ = 0;
    bool ready_ = false;

    Element *ring(size_t at) { return reinterpret_cast<Element *>(block_ + at); }
    static unsigned state(uint32_t context) { return (context >> 20) & 15u; }

    int command(bool event, unsigned channel, unsigned opcode, unsigned expected)
    {
        const uint32_t bit = 1u << channel, pending = event ? kEventPending : kChannelPending;
        const uint32_t clear = event ? kEventClear : kChannelClear;
        const uint32_t context = event ? kEventContext : channel ? kRxContext : kTxContext;
        port_.setGpi(clear, bit);
        port_.setGpi(event ? kEventCommand : kChannelCommand, (opcode << 24) | channel);
        const uint64_t began = port_.micros();
        for (;;) {
            const bool answered = port_.gpi(pending) & bit;
            if (answered) port_.setGpi(clear, bit);
            if (answered || state(port_.gpi(context)) == expected)
                return state(port_.gpi(context)) == expected ? kOk : kState;
            if (port_.micros() - began > 100000) return kCommandTimeout;
            port_.wait(50);
        }
    }

    bool set(uint32_t offset, uint32_t value, uint32_t mask = UINT32_MAX)
    {
        port_.setGpi(offset, value);
        return (port_.gpi(offset) & mask) == (value & mask);
    }

    int place(uint32_t context, uint32_t bell, uint32_t config, size_t at, unsigned entries)
    {
        const uint64_t base = physical_ + at;
        if (!set(context, config, 0xff000000u | (config & 0x1ffffu)) ||
            !set(context + 4, entries * uint32_t(sizeof(Element)), 0xffff) ||
            !set(context + 8, uint32_t(base)) || !set(context + 12, uint32_t(base >> 32))) return kReadback;
        port_.setGpi(bell + 4, uint32_t(base >> 32));
        return kOk;
    }

    // Only what the stock driver does for an engine without FIFO (bit 0 of 0x64): spi_geni_mas_setup (spi-msm-geni.ko 0x4760) then goes
    // to its DMA channels and leaves out geni_se_init, so 0x20, 0x24, 0x28 and 0xe30 stay as the firmware set them;
    // spi_geni_prepare_message (0x2148) selects the GPI mode.
    void prepareEngine()
    {
        port_.setSe(SE_GSI_EVENT_EN, 0);
        port_.setSe(SE_GENI_M_IRQ_CLEAR, UINT32_MAX);
        port_.setSe(SE_GENI_S_IRQ_CLEAR, UINT32_MAX);
        port_.setSe(SE_DMA_TX_IRQ_CLR, UINT32_MAX);
        port_.setSe(SE_DMA_RX_IRQ_CLR, UINT32_MAX);
        // Completion comes from the event ring alone: no interrupt line of the engine is used.
        port_.setSe(SE_IRQ_EN, 0);
        port_.setSe(SE_GENI_M_IRQ_EN, port_.se(SE_GENI_M_IRQ_EN) & ~(GENI_M_CMD_DONE | GENI_M_TX_FIFO_WATERMARK |
            GENI_M_RX_FIFO_WATERMARK | GENI_M_RX_FIFO_LAST));
        port_.setSe(SE_GENI_DMA_MODE_EN, GENI_DMA_MODE_EN);
        port_.setSe(SE_GSI_EVENT_EN, 0xf);
    }

public:
    uint32_t transfers = 0, notices = 0, lastEvent[4]{};

    constexpr explicit Spi(Port &port) : port_(port) {}
    bool ready() const { return ready_; }
    void stop() { ready_ = false; }

    // The whole interface is unused: nobody else runs it, or it lost its state with the power.
    bool idle()
    {
        return !state(port_.gpi(kTxContext)) && !state(port_.gpi(kRxContext)) && !state(port_.gpi(kEventContext));
    }

    int start(uint8_t *block, uint64_t physical, unsigned engine)
    {
        ready_ = false;
        if (!block || !physical || (physical & 0x3fff) || engine > 7) return kBadArgument;
        if (!idle()) return kNotIdle;
        if (port_.se(SE_GENI_STATUS) & GENI_STATUS_M_ACTIVE) return kSerialBusy;
        block_ = block;
        physical_ = physical;
        tx_ = rx_ = event_ = 0;
        for (size_t i = 0; i < kOut; ++i) block_[i] = 0;
        port_.publish(0, kOut);
        port_.step(20, uint32_t(physical >> 12));
        prepareEngine();
        port_.step(21, port_.se(SE_GENI_DMA_MODE_EN));

        // As the stock driver sets them. The line to the CPU stays closed at the interrupt controller.
        const uint32_t settings[][2] = {{kErrorClear, UINT32_MAX}, {kFatalClear, UINT32_MAX}, {kTransferClear, 1},
            {kTypeMask, 0x4f}, {kTransferMask, 1}, {kChannelMask, 3}, {kEventMask, 1}, {kErrorEnable, 1},
            {kFatalEnable, 15}, {kLineInterrupt, 1}};
        for (const auto &entry : settings) port_.setGpi(entry[0], entry[1]);

        port_.step(22, port_.gpi(kLineInterrupt));
        int rc = command(true, 0, 0, 1);
        port_.step(23, uint32_t(rc));
        if (!rc) rc = place(kEventContext, kEventBell, (16u << 24) | (1u << 16) | 2u, kEventRing, kEventEntries);
        if (rc) return rc;
        constexpr uint32_t eventZero[] = {0x20, 0x28, 0x2c, 0x30, 0x34}, channelZero[] = {0x64, 0x68, 0x6c};
        for (uint32_t offset : eventZero) port_.setGpi(kEventContext + offset, 0);
        port_.setGpi(kEventBell, uint32_t(physical_ + kEventRing + (kEventEntries - 1) * sizeof(Element)));
        for (unsigned channel = 0; channel < 2; ++channel) {
            const uint32_t context = channel ? kRxContext : kTxContext;
            if ((rc = command(false, channel, 0, 1))) return rc;
            rc = place(context, channel ? kRxBell : kTxBell, (16u << 24) | (channel ? 0 : 1u << 3) | 2u,
                       channel ? kRxRing : kTxRing, kChannelEntries);
            if (rc) return rc;
            // Partner channel, SPI, serial engine number.
            if (!set(context + 0x60, (channel ? 0 : 1u << 16) | (1u << 4) | engine)) return kReadback;
            for (uint32_t offset : channelZero) port_.setGpi(context + offset, 0);
            port_.setGpi(context + 0x5c, 1);
        }
        port_.step(24, port_.gpi(kRxContext));
        for (unsigned channel = 0; channel < 2; ++channel)
            if ((rc = command(false, channel, 1, 2))) return rc;
        port_.step(25, port_.gpi(kRxContext));
        ready_ = true;
        return kOk;
    }

    // After any error the caller goes back to the pins; the DMA block must then stay allocated.
    int transfer(const uint8_t *out, uint8_t *in, size_t bytes, const Clock &clock)
    {
        if (!ready_) return kStopped;
        if (!out || !bytes || bytes > kPayload || clock.source > 7 || !clock.divider || clock.divider > 0xfff || !clock.hz)
            return kBadArgument;
        const int rc = run(out, in, uint32_t(bytes), clock);
        if (rc) ready_ = false;
        else ++transfers;
        return rc;
    }

private:
    int run(const uint8_t *out, uint8_t *in, uint32_t bytes, const Clock &clock)
    {
        if (state(port_.gpi(kTxContext)) != 2 || state(port_.gpi(kRxContext)) != 2) return kState;
        __builtin_memcpy(block_ + kOut, out, bytes);
        port_.publish(kOut, bytes);
        port_.fetch(kIn, bytes);        // no stale line may be written back over the received bytes

        const uint64_t from = physical_ + kOut, to = physical_ + kIn;
        const Element list[3] = {
            // 8-bit words, packed both ways; mode 0; clock; "configuration", chained.
            {{(3u << 24) | 4u, 0, (clock.source << 16) | clock.divider, (0x22u << 16) | 1u}},
            // Full duplex on chip select 0; length; "go", linked to the receive channel, chained.
            {{3u, 0, bytes, (0x20u << 16) | (1u << 11) | 1u}},
            {{uint32_t(from), uint32_t(from >> 32), bytes, (0x10u << 16) | (1u << 9)}},
        };
        uint64_t terminal[2]{};
        for (const auto &element : list) {
            terminal[0] = physical_ + kTxRing + tx_ * sizeof(Element);
            ring(kTxRing)[tx_] = element;
            tx_ = (tx_ + 1) % kChannelEntries;
        }
        terminal[1] = physical_ + kRxRing + rx_ * sizeof(Element);
        ring(kRxRing)[rx_] = {{uint32_t(to), uint32_t(to >> 32), bytes, 0x10u << 16}};
        rx_ = (rx_ + 1) % kChannelEntries;
        port_.publish(0, kEventRing);

        const uint64_t began = port_.micros();
        const uint64_t expected = uint64_t(bytes) * 8000000u / clock.hz, limit = 2 * expected + 50000;
        port_.setGpi(kTxBell, uint32_t(physical_ + kTxRing + tx_ * sizeof(Element)));
        port_.setGpi(kRxBell, uint32_t(physical_ + kRxRing + rx_ * sizeof(Element)));
        port_.wait(unsigned(expected));

        unsigned done = 0;
        while (done != 3) {
            const uint32_t at = port_.gpi(kEventContext + 0x10) - uint32_t(physical_ + kEventRing);
            if (at >= kEventEntries * sizeof(Element) || at % sizeof(Element)) return kBadEvent;
            const unsigned stop = at / sizeof(Element);
            if (stop != event_) {
                port_.fetch(kEventRing, kEventEntries * sizeof(Element));
                for (; event_ != stop; event_ = (event_ + 1) % kEventEntries) {
                    const Element event = ring(kEventRing)[event_];
                    for (unsigned i = 0; i < 4; ++i) lastEvent[i] = event.w[i];
                    const unsigned type = (event.w[3] >> 16) & 255u, channel = event.w[3] >> 24, code = event.w[2] >> 24;
                    if (type == 0x31) { ++notices; continue; }   // note of the serial engine, carries no completion
                    const uint64_t pointer = (uint64_t(event.w[1]) << 32) | event.w[0];
                    if (type != 0x22 || channel > 1 || (done & (1u << channel)) || pointer != terminal[channel]) return kBadEvent;
                    if ((code != 1 && code != 2) || (event.w[3] & 0xffffu) == 16) return kEngineError;
                    if (channel == 1 && (event.w[2] & 0xffffffu) != bytes) return kShort;
                    done |= 1u << channel;
                }
                port_.setGpi(kTransferClear, 1);
                port_.setGpi(kEventBell, uint32_t(physical_ + kEventRing +
                    ((event_ + kEventEntries - 1) % kEventEntries) * sizeof(Element)));
                continue;
            }
            if ((port_.gpi(kErrorStatus) & 1u) || (port_.gpi(kFatalStatus) & 15u)) return kEngineError;
            const uint64_t spent = port_.micros() - began;
            if (spent > limit) return kTimeout;
            port_.wait(spent > expected + 500 ? 1000 : 5);
        }
        while (port_.se(SE_GENI_STATUS) & GENI_STATUS_M_ACTIVE) {
            if (port_.micros() - began > limit) return kSerialBusy;
            port_.wait(1);
        }
        if (in) {
            port_.fetch(kIn, bytes);
            __builtin_memcpy(in, block_ + kIn, bytes);
        }
        return kOk;
    }
};

} // namespace PadGpi
