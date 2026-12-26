// SPDX-License-Identifier: BSD-2-Clause-Patent
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package -I sources/UniXNU/drivers/QcomGeniSpi tests/pad_touch_gpi.cpp -o /tmp/t && /tmp/t
// A stand-in for the DMA engine that reads the descriptors as the hardware does. It keeps its own copy of
// memory, so a missing cache operation shows up as wrong data.
#undef NDEBUG
#include "PadTouchGpi.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
using namespace PadGpi;

enum Fault { None, Silent, ShortRead, ErrorCode, WrongPointer, NoAllocate, Fatal, Notice, Busy };

struct Machine {
    static constexpr uint64_t Pa = 0x8a4c00000;
    alignas(1024) uint8_t cpu[kBlock]{};
    std::vector<uint8_t> ram = std::vector<uint8_t>(kBlock, 0xee);
    std::map<uint32_t, uint32_t> g, s;
    unsigned txRead = 0, rxRead = 0, eventWrite = 0, served = 0;
    uint64_t now = 0;
    size_t lastBytes = 0;
    uint32_t lastClock = 0;
    Fault fault = None;

    uint32_t gpi(uint32_t reg)
    {
        if (reg == kEventContext + 0x10) return uint32_t(Pa + kEventRing + eventWrite * 16);
        return g[reg];
    }
    uint32_t se(uint32_t reg) { return reg == SE_GENI_STATUS ? (fault == Busy) : s[reg]; }
    void setSe(uint32_t reg, uint32_t value) { s[reg] = value; }
    void publish(size_t at, size_t bytes) { memcpy(ram.data() + at, cpu + at, bytes); }
    void fetch(size_t at, size_t bytes) { memcpy(cpu + at, ram.data() + at, bytes); }
    uint64_t micros() { return now; }
    void wait(unsigned us) { now += us + 1; }
    unsigned lastStep = 0;
    void step(unsigned number, uint32_t) { assert(number > lastStep || number == 20); lastStep = number; }

    void event(unsigned channel, uint64_t pointer, uint32_t bytes, uint32_t code, uint32_t type = 0x22)
    {
        const Element e{{uint32_t(pointer), uint32_t(pointer >> 32), (code << 24) | bytes, (channel << 24) | (type << 16)}};
        memcpy(ram.data() + kEventRing + eventWrite * 16, &e, 16);
        eventWrite = (eventWrite + 1) % kEventEntries;
    }
    Element element(size_t ring, unsigned at) { Element e; memcpy(&e, ram.data() + ring + at * 16, 16); return e; }

    void serve(uint32_t rxBell)
    {
        assert(rxBell == uint32_t(Pa + kRxRing + ((rxRead + 1) % 64) * 16));
        assert(g[kTxBell] == uint32_t(Pa + kTxRing + ((txRead + 3) % 64) * 16));
        const Element config = element(kTxRing, txRead), go = element(kTxRing, (txRead + 1) % 64);
        const unsigned lastTx = (txRead + 2) % 64, lastRx = rxRead;
        const Element from = element(kTxRing, lastTx), to = element(kRxRing, lastRx);
        txRead = (txRead + 3) % 64;
        rxRead = (rxRead + 1) % 64;
        assert(config.w[3] == 0x220001 && config.w[0] == 0x03000004 && go.w[3] == 0x200801 && go.w[0] == 3);
        assert(from.w[3] == 0x100200 && to.w[3] == 0x100000 && go.w[2] == from.w[2] && from.w[2] == to.w[2]);
        lastBytes = from.w[2];
        lastClock = config.w[2];
        const uint64_t a = (uint64_t(from.w[1]) << 32 | from.w[0]) - Pa, b = (uint64_t(to.w[1]) << 32 | to.w[0]) - Pa;
        assert(a == kOut && b == kIn && lastBytes <= kPayload);
        if (fault == Silent) return;
        if (fault == Fatal) { g[kErrorStatus] = 1; return; }
        for (size_t i = 0; i < lastBytes; ++i) ram[b + i] = uint8_t(ram[a + i] ^ 0x5a);
        const uint64_t txTail = Pa + kTxRing + lastTx * 16, rxTail = Pa + kRxRing + lastRx * 16;
        if (fault == Notice) event(0, 0, 0, 0, 0x31);
        event(1, rxTail, uint32_t(lastBytes) - (fault == ShortRead), 1);
        event(0, txTail + (fault == WrongPointer ? 16 : 0), uint32_t(lastBytes), fault == ErrorCode ? 4 : 2);
        ++served;
    }

    void setGpi(uint32_t reg, uint32_t value)
    {
        if (reg == kChannelClear) { g[kChannelPending] &= ~value; return; }
        if (reg == kEventClear) { g[kEventPending] &= ~value; return; }
        if (reg == kErrorClear || reg == kFatalClear) return;
        if (reg == kChannelCommand || reg == kEventCommand) {
            const bool ev = reg == kEventCommand;
            const unsigned channel = value & 255, opcode = value >> 24;
            const uint32_t ctx = ev ? kEventContext : channel ? kRxContext : kTxContext;
            if (fault == NoAllocate) return;
            const unsigned before = (g[ctx] >> 20) & 15;
            assert(opcode == 0 ? before == 0 : opcode == 1 && !ev && before == 1);
            g[ctx] = (g[ctx] & ~(15u << 20)) | ((opcode + 1) << 20);
            g[ev ? kEventPending : kChannelPending] |= 1u << channel;
            return;
        }
        if (reg == kTxContext || reg == kRxContext || reg == kEventContext)
            value = (value & ~(15u << 20)) | (g[reg] & (15u << 20));   // the state belongs to the hardware
        g[reg] = value;
        if (reg == kRxBell) serve(value);
    }
};

static const Clock twelve{5, 8, 12000000};

static void ordinary()
{
    Machine m;
    Spi<Machine> spi(m);
    assert(spi.start(m.cpu, Machine::Pa + 4, 4) == kBadArgument && spi.start(m.cpu, Machine::Pa, 4) == kOk && spi.ready());
    assert(m.g[kTxContext] == ((16u << 24) | (2u << 20) | 0xa) && m.g[kRxContext] == ((16u << 24) | (2u << 20) | 2));
    assert(m.g[kTxContext + 0x60] == 0x10014 && m.g[kRxContext + 0x60] == 0x14 && m.g[kEventContext + 4] == 2048);
    assert(m.g[kEventBell] == uint32_t(Machine::Pa + kEventRing + 127 * 16));
    // The firmware's own settings stay, as in the stock driver.
    assert(!m.s.count(GENI_FORCE_DEFAULT_REG) && !m.s.count(GENI_OUTPUT_CTRL) && !m.s.count(SE_GENI_CGC_CTRL) && !m.s.count(SE_DMA_GENERAL_CFG));
    assert(m.lastStep == 25 && m.s[SE_GSI_EVENT_EN] == 15 && m.s[SE_GENI_DMA_MODE_EN] == 1 && m.s[SE_IRQ_EN] == 0);
    assert(spi.start(m.cpu, Machine::Pa, 4) == kNotIdle);
    assert(spi.start(m.cpu, Machine::Pa, 4) == kNotIdle && !spi.ready());

    Machine n;
    Spi<Machine> run(n);
    assert(run.start(n.cpu, Machine::Pa, 4) == kOk);
    std::vector<uint8_t> out(kPayload), in(kPayload + 1);
    // Enough rounds to go around every ring several times, in the sizes the touch chip uses.
    const size_t sizes[] = {1, 2, 8, 122, 257, 8194, 63 * 1024 + 1, kPayload};
    for (unsigned round = 0; round < 400; ++round) {
        const size_t bytes = sizes[round % 8];
        if (round % 5 == 0) n.fault = Notice; else n.fault = None;
        for (size_t i = 0; i < bytes; ++i) out[i] = uint8_t(i * 7 + round);
        memset(in.data(), 0, in.size());
        assert(run.transfer(out.data(), round % 3 ? in.data() : nullptr, bytes, twelve) == kOk);
        assert(n.lastBytes == bytes && n.lastClock == ((5u << 16) | 8));
        for (size_t i = 0; round % 3 && i < bytes; ++i) assert(in[i] == uint8_t(out[i] ^ 0x5a));
        assert(in[bytes] == 0);
        assert(n.g[kEventBell] == uint32_t(Machine::Pa + kEventRing + ((n.eventWrite + 127) % 128) * 16));
    }
    assert(n.served == 400 && run.transfers == 400 && run.notices == 80);
    assert(run.transfer(out.data(), in.data(), kPayload + 1, twelve) == kBadArgument && run.ready());
    assert(run.transfer(out.data(), in.data(), 0, twelve) == kBadArgument);

    // The interface lost its state with the power: noticed before a doorbell, then set up afresh.
    n.g[kTxContext] = n.g[kRxContext] = n.g[kEventContext] = 0;
    assert(run.transfer(out.data(), in.data(), 8, twelve) == kState && !run.ready() && n.served == 400);
    n.txRead = n.rxRead = n.eventWrite = 0;
    n.fault = None;
    assert(run.idle() && run.start(n.cpu, Machine::Pa, 4) == kOk);
    assert(run.transfer(out.data(), in.data(), 8, twelve) == kOk);
}

static void failures()
{
    const struct { Fault fault; int rc; } cases[] = {{Silent, kTimeout}, {ShortRead, kShort}, {ErrorCode, kEngineError},
        {WrongPointer, kBadEvent}, {Fatal, kEngineError}, {Busy, kSerialBusy}};
    for (const auto &c : cases) {
        Machine m;
        Spi<Machine> spi(m);
        assert(spi.start(m.cpu, Machine::Pa, 4) == kOk);
        uint8_t out[122]{}, in[122];
        memset(in, 0x11, sizeof(in));
        m.fault = c.fault;
        const uint64_t began = m.now;
        assert(spi.transfer(out, in, sizeof(out), twelve) == c.rc);
        assert(m.now - began < 60000);                            // the pins take over soon
        assert(in[0] == 0x11 && !spi.ready());                      // nothing of a failed transfer reaches the caller
        assert(spi.transfer(out, in, sizeof(out), twelve) == kStopped);
    }
    Machine m;
    m.fault = NoAllocate;
    Spi<Machine> spi(m);
    assert(spi.start(m.cpu, Machine::Pa, 4) == kCommandTimeout && !spi.ready());
    Machine busy;
    busy.fault = Busy;
    Spi<Machine> other(busy);
    assert(other.start(busy.cpu, Machine::Pa, 4) == kSerialBusy);
}

static void clocks()
{
    // Values of the stock table: 300 MHz * 384 / 15625, 300 / 4, 600 / 6.
    assert(clockRate(0x2601, 384, ~(15625u - 384)) == 7372800);
    assert(clockRate(0x607, 0, 0) == 75000000 && clockRate(0x10b, 0, 0) == 100000000 && clockRate(0, 0, 0) == 19200000);
    std::map<uint32_t, uint32_t> r{{0x14, 1}, {0x1c, 0}, {0x20, 0x2601}, {0x60, 4}, {0xa0, ~(25u - 4)}, {0x24, 0x607}, {0x28, 0x10b}};
    const auto read = [&](uint32_t at) { return r[at]; };
    Clock c = pickClock(read, 12000000);
    assert(c.source == 1 && c.divider == 4 && c.hz == 12000000);
    r.erase(0x20); r[0x20] = 0x607; r.erase(0x24); r.erase(0x28);   // 19.2 then 75, then unused entries
    c = pickClock(read, 12000000);
    assert(c.source == 1 && c.divider == 7 && c.hz == 10714285);
    std::map<uint32_t, uint32_t> plain{{4, 0}};
    c = pickClock([&](uint32_t at) { return plain[at]; }, 12000000);
    assert(c.source == 0 && c.divider == 2 && c.hz == 9600000);
    plain[4] = 0x500;                                                // a source this table does not know
    assert(pickClock([&](uint32_t at) { return plain[at]; }, 12000000).hz == 0);
}

// The SMMU as it is on this tablet (recorded: id0 4c017e6b, id1 60000047), refusing every stream without an entry.
static void streams()
{
    std::map<uint32_t, uint32_t> r{{0, 0x260406}, {0x20, 0x4c017e6b}, {0x24, 0x60000047}, {0x28, 0x5511}};
    for (uint32_t i = 0; i < 0x6b; ++i) r[0xc00 + 4 * i] = 2u << 16;
    r[0x800] = 0x80000040; r[0xc00] = 67;                             // USB, on the bank that would be taken first
    r[0x808] = 0x80201c00; r[0xc08] = 3;
    const auto read = [&](uint32_t at) { return r[at]; };
    const auto write = [&](uint32_t at, uint32_t value) { r[at] = value; };
    const auto reaches = [&](uint32_t stream) {                       // the bank a stream ends in; -1 when it is refused
        int bank = -1;
        for (uint32_t i = 0; i < 0x6b; ++i) {
            const uint32_t match = r[0x800 + 4 * i];
            if (!(match >> 31) || ((match ^ stream) & 0x7fff & ~(match >> 16))) continue;
            assert(bank == -1);
            bank = ((r[0xc00 + 4 * i] >> 16) & 3) ? -1 : int(r[0xc00 + 4 * i] & 255);
        }
        return bank;
    };
    assert(reaches(0xb6) == -1 && reaches(0xa3) == -1);
    const auto before = r;
    Route route{};
    unsigned last = 13;
    assert(attachStreams(read, write, [&](unsigned n, uint32_t) { assert(n == ++last); }, route) && last == 16);
    assert(route.bank == 66 && route.slot[0] == 1 && route.slot[1] == 3);
    assert(reaches(0xb6) == 66 && reaches(0xa3) == 66 && reaches(0x40) == 67 && reaches(0x1c20) == 3 && reaches(0xa2) == -1);
    assert(r[0x1000 + 4 * 66] == 0x10000 && r[0x1800 + 4 * 66] == 1 && r[(128 + 66) * 4096] == 0);
    for (const auto &[at, value] : before)
        if (at != 0x804 && at != 0xc04 && at != 0x80c && at != 0xc0c && at != 0x1000 + 4 * 66 && at != 0x1800 + 4 * 66) assert(r[at] == value);
    // Somebody has one of them already: nothing is written.
    for (const uint32_t stream : kStreams) {
        r = before;
        r[0x810] = 0x80000000u | stream; r[0xc10] = 5;
        assert(!attachStreams(read, [](uint32_t, uint32_t) { assert(false); }, [](unsigned, uint32_t) {}, route));
    }
}

int main()
{
    streams();
    ordinary();
    failures();
    clocks();
    puts("pad_touch_gpi: ok");
}
