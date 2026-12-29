// The PCIe link of the Wi-Fi chip around a sleep: package/PadWifiPower.inc and PadWifiLinkSleep.inc as they are, against a model of the
// controller, its clocks and power domains, the pins and the chip. An access without power is a panic on the tablet and ends the test here.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <map>
#include <string>
#include <sys/mman.h>

using wait_result_t = int; using thread_t = void *;
static bool quiet = true;
[[noreturn]] static void die(const char *format, ...) {
    va_list args; va_start(args, format); fputs("PANIC: ", stdout); vprintf(format, args); puts(""); va_end(args); fflush(stdout); _exit(3);
}
constexpr uint32_t On = 1u << 31, GCC = 0x100000, TCSR = 0x1ff1000, PARF = 0x1c00000, PHY = 0x1c06000, DBI = 0x60000000, ATU = 0x60001000,
                   CFG = 0x60100000, BAR = 0x60400000, SMMU = 0x15000000, WLAN = 0xf110000, PINS = 0xf15e000, BHI = 0x100;
struct Fault {
    unsigned badTrainings = 0;      // so many trainings without a link
    bool firmwareLost = false, chipDead = false, noL23 = false, stuckDomain = false, contextLost = false, notInM3 = false, silent = false, noPower = false;
    bool collapseBit = true;        // what the domains' own bit reads at the start
} fault;
static struct Soc {
    std::map<uint32_t, uint32_t> reg;
    unsigned ms = 0, trainings = 0, powerCycles = 0, turnoffAt = 0;
    bool core = false, phy = false, link = false, firmware = false, mhiM3 = false, config = true, d3 = false, down = false;
    std::string trace;

    static uint32_t *memory(uint32_t a) { return reinterpret_cast<uint32_t *>(uintptr_t(a)); }
    void note(const char *what) { trace += what; trace += ' '; }
    bool clock(unsigned bit) { return core && (reg[GCC + 0x52008] >> bit & 1); }
    bool controller() { return core && phy && clock(2) && clock(3); }
    bool chipOn() { return reg[WLAN + 4] & 2; }
    bool perst() { return !(reg[PINS + 4] & 2); }
    // The configuration page is real memory, because the code under test uses a pointer there: out of reach while the link is down.
    void page() { if (mprotect(memory(CFG), 0x1000, link ? PROT_READ | PROT_WRITE : PROT_NONE)) die("mprotect"); }
    void chipReset() {      // PERST# or no link: the configuration is that of a chip after a reset; the firmware is not touched
        link = true; page();
        uint32_t *c = memory(CFG);
        memset(c, 0, 0x1000);
        c[0] = 0x110717cb; c[1] = 0x00100000; c[3] = 0; c[4] = 4; c[0x34 / 4] = 0x40;
        c[0x40 / 4] = 0xffc35001; c[0x50 / 4] = 0x01807005; c[0x70 / 4] = 0x00020010;
        c[0x78 / 4] = 0x00092810; c[0x80 / 4] = 0x10120000; c[0x100 / 4] = 0x14820001; c[0x148 / 4] = 0x00010018;
        link = false; page(); config = false; d3 = false;
    }
    void chipOff() { firmware = mhiM3 = false; chipReset(); }
    void update() {
        const bool wasCore = core, wasPhy = phy;
        auto on = [&](uint32_t gdscr, uint32_t vote) {
            if (fault.stuckDomain) return true;
            if (fault.noPower) return false;
            const bool given = reg[GCC + 0x5214c] & vote, bit = reg[gdscr] & 1;
            return !(given && (bit || !fault.collapseBit));
        };
        core = on(GCC + 0x6b004, 1); phy = on(GCC + 0x6c000, 8);
        if ((wasCore && !core) || (wasPhy && !phy)) forget();
        if (link && (!controller() || perst() || !chipOn())) { link = false; page(); chipReset(); }
        for (uint32_t a : {GCC + 0x6b004, GCC + 0x6c000}) memory(a)[0] = read(a);     // read through a pointer by opd2404_wifi_link_powered
    }
    void forget() {
        for (auto it = reg.begin(); it != reg.end();)
            it = (it->first >= PARF && it->first < PHY + 0x2000) || (it->first >= DBI && it->first < ATU + 0x1000) ? reg.erase(it) : ++it;
        reg[DBI] = 0x011017cb; reg[PHY + 0x214] = 0x40;
        if (link) { link = false; page(); chipReset(); }
    }
    void need(uint32_t a) {
        if ((a >= PARF && a < PHY + 0x2000) || (a >= DBI && a < ATU + 0x1000)) {
            if (!controller()) die("access to %08x without power or clocks", a);
        } else if (a >= CFG && a < BAR + 0x200000) {
            if (!link) die("access to %08x without a link", a);
            if (!(reg[ATU + (a >= BAR ? 0x204 : 4)] & On)) die("access to %08x without a window", a);
            if (a >= BAR && ((memory(CFG)[1] & 2) == 0 || (memory(CFG)[4] & ~15u) != BAR || d3)) die("access to %08x: the chip does not decode it", a);
        }
    }
    uint32_t read(uint32_t a) {
        need(a);
        if (a >= CFG && a < CFG + 0x1000) return memory(a)[0];
        auto halted = [&](bool runs) { return runs ? 0u : On; };
        switch (a) {
        case GCC + 0x6b004: return (reg[a] & 0x7fffffff) | (core ? On : 0);
        case GCC + 0x6c000: return (reg[a] & 0x7fffffff) | (phy ? On : 0);
        case GCC + 0x6b020: return halted(clock(0));
        case GCC + 0x6b02c: return halted(clock(1));
        case GCC + 0x6b038: return halted(clock(2));
        case GCC + 0x6b03c: return halted(clock(3));
        case GCC + 0x6b048: return halted(clock(4) && !(reg[GCC + 0x6b070] & 3) && !(reg[PHY + 0x214] & 0x40));
        case GCC + 0x6b074: case GCC + 0x6b058: return reg[a] & ~1u;
        case PARF + 0x28: return turnoffAt && !fault.noL23 && ms >= turnoffAt + 4 ? 0x180 : 0;
        case DBI + 0x80: return link ? 1u << 29 : 0;
        case DBI + 0x728: return link ? 0x11 : 3;
        case DBI + 0x72c: return link ? 16 : 0;
        case BAR + 8: return 0x01000000;
        case BAR + 0x28: return fault.silent ? 0xffffffff : BHI;
        case BAR + BHI + 0x28: return firmware ? 2 : 0;
        case BAR + 0x48: return firmware ? (mhiM3 && !fault.notInM3 ? 0x501 : 0x201) : 0;
        }
        if (a >= BAR && a < BAR + 0x200000) return 0;
        return reg[a];
    }
    void write(uint32_t a, uint32_t v) {
        need(a);
        if (a >= CFG && a < CFG + 0x1000) {
            uint32_t *c = memory(CFG);
            const uint32_t was = memory(a)[0];
            memory(a)[0] = a == CFG + 0x10 ? (v & ~0x1fffffu) | 4 : v;      // BAR0: 2 MiB, 64 bits
            if (a == CFG + 4) {
                if ((v & 4) && !(was & 4)) {
                    note("master");
                    if (!sid()) die("bus master before the stream table");
                    if (!restored()) die("bus master before the configuration");
                }
                if (!(v & 4) && (was & 4)) note("nomaster");
            }
            if (a == CFG + 0x44) {
                if ((c[1] & 4)) die("D3hot with the bus master on");
                if ((v & 3) == 3) { d3 = true; note("d3"); }
                if (v & 0x8000) die("PME status cleared");
            }
            return;
        }
        if (a >= BAR) die("a write to the chip at %08x", a);
        const uint32_t was = reg[a];
        reg[a] = v;
        if (a == DBI + 0xf24 && v == 0x10) { if (!d3) die("PME_TURNOFF before D3hot"); turnoffAt = ms ? ms : 1; note("turnoff"); }
        if (a == PINS + 4 && (was & 2) && !(v & 2)) { note("perst"); chipReset(); }
        if (a == PINS + 4 && !(was & 2) && (v & 2)) {
            if (!controller() || (read(PHY + 0x214) & 0x40)) die("PERST# released before the clocks run");
            if (!(reg[TCSR + 0x100] & 1)) die("PERST# released without the reference clock");
        }
        if (a == WLAN + 4 && (was & 2) && !(v & 2)) { note("chipoff"); ++powerCycles; chipOff(); }
        if (a == GCC + 0x6b000 && (v & 1)) {        // whether the reset reaches this one is not known: assume not
            const uint32_t kept = reg[PARF + 0x2c4];
            forget(); reg[PARF + 0x2c4] = kept;
        }
        if (a == PHY + 0x244 && v == 3 && (reg[PHY + 0x240] & 1) && (reg[TCSR + 0x100] & 1)) reg[PHY + 0x214] = 0;
        if (a == PHY + 0x240 && v == 0) { if (!perst()) die("the PHY goes before PERST#"); note("phyoff"); reg[PHY + 0x214] = 0x40; }
        if (a == PARF + 0x1b0 && (v & 0x100) && !(was & 0x100)) train();
        if (a == GCC + 0x5214c && (v & 9) == 9) { if (clock(0)) die("the domains go before the clocks"); note("collapse"); down = true; }
        update();
        if (!core && !phy && down) { note("off"); down = false; }
    }
    void train() {
        ++trainings; note("train");
        if (perst() || !chipOn() || !controller() || (reg[PHY + 0x214] & 0x40) || reg[PARF + 0x40] & 1 || reg[PARF + 0x2c4] & 1) return;
        if (fault.badTrainings) { --fault.badTrainings; return; }
        if (fault.chipDead) return;
        turnoffAt = 0; link = true; page();
        if (fault.firmwareLost) firmware = mhiM3 = false;
    }
    bool sid() { for (unsigned i = 0; i < 256; ++i) if (reg[PARF + 0x2000 + 4 * i] == 0x01000100) return true; return false; }
    bool restored();
} soc;

struct Map { uint32_t at; uintptr_t getVirtualAddress() const { return at; } void retain() {} };
struct MapRef { Map map; bool valid; explicit operator bool() const { return valid; } Map *operator->() { return &map; } bool operator!() const { return !valid; } };
static MapRef padMapA750Mmio(uint64_t physical, uint64_t, bool = false) { return {{uint32_t(physical)}, true}; }
static uint32_t read32(uintptr_t base, unsigned offset) { return soc.read(uint32_t(base) + offset); }
static void write32(uintptr_t base, unsigned offset, uint32_t value) { soc.write(uint32_t(base) + offset, value); }
uint32_t padUpdateQupSerialVotes(volatile uint32_t *reg, uint32_t mask, uint32_t value) {
    const uint32_t a = uint32_t(uintptr_t(reg)), old = soc.read(a);
    soc.write(a, (old & ~mask) | value); return old;
}
static void IOSleep(unsigned ms) { soc.ms += ms; }
static void IODelay(unsigned) {}
static void IOLog(const char *format, ...) { if (quiet) return; va_list args; va_start(args, format); vprintf(format, args); va_end(args); }
template <class T> static bool PE_get_default(const char *, T *value, size_t) { *value = 4; return true; }
template <class T> static bool PE_parse_boot_argn(const char *, T *, size_t) { return false; }
static int current_thread() { return 0; }
static void thread_terminate(int) {}
static uintptr_t gExtraCb = SMMU + 0x40000, gExtraSmmu = SMMU;
static uint32_t native_ufs_extra_stream = 0x80000000u | 5 | (9 << 16);
static unsigned padA750CxReady = 1;
#include "PadWifiPcie.inc"
#include "PadWifiPower.inc"

static uint32_t before[0x400];
// Everything the driver had set up in the chip's configuration, except the bus master, the power state and status bits.
bool Soc::restored() {
    if (!before[0]) return true;
    const uint32_t *c = memory(CFG);
    for (unsigned o : {0x0cu, 0x10u, 0x14u, 0x3cu, 0x50u, 0x54u, 0x58u, 0x5cu, 0x60u, 0x14cu}) if (c[o / 4] != before[o / 4]) { printf("%x: %x, was %x\n", o, c[o / 4], before[o / 4]); return false; }
    for (unsigned o : {0x78u, 0x80u, 0x98u, 0xa0u}) if ((c[o / 4] ^ before[o / 4]) & 0xffff) { printf("%x: %x, was %x\n", o, c[o / 4], before[o / 4]); return false; }
    return ((c[1] ^ before[1]) & 0xfffb) == 0;
}

static void start(Fault f) {
    fault = f; before[0] = 0;
    soc.reg.clear(); soc.trace.clear(); soc.ms = soc.trainings = soc.powerCycles = soc.turnoffAt = 0;
    soc.core = soc.phy = soc.link = soc.firmware = soc.mhiM3 = false;
    soc.reg[GCC + 0x6b004] = soc.reg[GCC + 0x6c000] = 0x0022a000 | f.collapseBit;
    soc.reg[GCC + 0x5214c] = 9; soc.reg[GCC + 0x52008] = 0xffc00080; soc.reg[GCC + 0x52000] = 0x00200401;
    soc.reg[SMMU + 0x40000] = 0x61; soc.reg[SMMU + 0x40020] = 0x89abc000; soc.reg[SMMU + 0x40030] = 0x800020;
    soc.reg[SMMU + 0x814] = 0x80001401; soc.reg[SMMU + 0xc14] = 9;
    soc.reg[PINS + 4] = 0; soc.update(); soc.forget();
    padWifiPcie = {}; padWifiPower = {}; padWifiLink = {};
    Fault normal; normal.collapseBit = f.collapseBit; fault = normal;
    padObserveWifiPcie();
    padWifiPowerThread(nullptr, 0);
    if (padWifiPower.step != 18 || !opd2404_wifi_link_powered()) die("the start failed at step %u", padWifiPower.step);
    // What the driver sets up later: interrupts, request size, link power saving off, latency tolerance, bus master; firmware; then M3.
    uint32_t *c = Soc::memory(CFG);
    c[3] = 0x10; c[0x3c / 4] = 0x18d; c[0x54 / 4] = 0x98000000; c[0x58 / 4] = 0; c[0x5c / 4] = 0; c[0x60 / 4] = 0xfffffffe; c[0x50 / 4] |= 1u << 16;
    c[0x78 / 4] = 0x00095937; c[0x80 / 4] = 0x10120140; c[0x98 / 4] = 0x409; c[0xa0 / 4] = 3; c[0x14c / 4] = 0x10031003;
    c[1] |= 6;
    soc.firmware = soc.mhiM3 = soc.config = true;
    memcpy(before, c, 0x1000);
    fault = f; soc.trace.clear(); soc.ms = soc.trainings = soc.powerCycles = 0;
}

static int failures;
static void expect(const char *name, bool good) { printf("%s %s: %s(%u ms)\n", good ? "ok  " : "FAIL", name, soc.trace.c_str(), soc.ms); failures += !good; soc.trace.clear(); soc.ms = 0; }
static bool sharedVotesKept() { return (soc.reg[GCC + 0x52008] & 0xffffff80) == 0xffc00080 && (soc.reg[GCC + 0x52000] & 0x00200401) == 0x00200401; }
static const std::string Down = "nomaster d3 turnoff perst phyoff collapse off ", Up = "train master ";
static bool running() { return padWifiPower.step == 18 && soc.link && (Soc::memory(CFG)[1] & 6) == 6 && soc.restored() && soc.read(PINS + 0x1000) == 7; }
static bool dark() { return !soc.core && !soc.phy && !(soc.reg[GCC + 0x52008] & 0x7f) && !(soc.reg[TCSR + 0x100] & 1) && !opd2404_wifi_link_powered(); }

extern "C" void segv(int) { die("the configuration was touched without a link"); }

int main(int argc, char **) {
    quiet = argc < 2;
    signal(SIGSEGV, segv); signal(SIGBUS, segv);
    // opd2404_wifi_link_powered reads these two through a pointer.
    for (uint32_t at : {CFG, GCC + 0x6b000}) {
        const size_t bytes = at == CFG ? 0x1000 : 0x2000;
        if (mmap(Soc::memory(at), bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != Soc::memory(at)) { perror("mmap"); return 77; }
    }
    for (bool bit : {true, false}) {
        Fault f; f.collapseBit = bit;
        start(f);
        int r = opd2404_wifi_link_suspend();
        expect("down", !r && soc.trace == Down && dark() && soc.firmware && sharedVotesKept() && padWifiLink.l23 && soc.ms < 40 && !(soc.reg[PINS + 0x1000] & 0x3c));
        r = opd2404_wifi_link_resume();
        expect("up", !r && soc.trace == Up && running() && soc.firmware && soc.mhiM3 && !soc.powerCycles && sharedVotesKept() && soc.ms < 100);
        for (int i = 0; i < 20; ++i) if (opd2404_wifi_link_suspend() || !dark() || opd2404_wifi_link_resume() || !running()) { ++failures; puts("FAIL again"); break; }
    }
    { Fault f; f.noL23 = true; start(f); const int r = opd2404_wifi_link_suspend();
      expect("no answer to the turn-off", !r && soc.trace == Down && dark() && !padWifiLink.l23 && soc.ms >= 100 && soc.ms < 130);
      expect("and up", !opd2404_wifi_link_resume() && running()); }
    { Fault f; f.notInM3 = true; start(f); const int r = opd2404_wifi_link_suspend();
      expect("not in M3: refused", r < 0 && soc.trace.empty() && soc.link && soc.restored() && (Soc::memory(CFG)[1] & 4)); }
    { Fault f; f.stuckDomain = true; start(f); const int r = opd2404_wifi_link_suspend();
      expect("a domain stays on", !r && opd2404_wifi_link_powered());
      expect("and up", !opd2404_wifi_link_resume() && running()); }
    for (unsigned bad : {1u, 3u}) { Fault f; start(f); opd2404_wifi_link_suspend(); soc.trace.clear(); soc.ms = 0; fault.badTrainings = bad;
      const int r = opd2404_wifi_link_resume();
      expect("trainings fail first", !r && running() && soc.trainings == bad + 1 && !soc.powerCycles && soc.firmware); }
    { Fault f; start(f); opd2404_wifi_link_suspend(); fault.badTrainings = 5; const int r = opd2404_wifi_link_resume();
      expect("four trainings fail: restart", r == 1 && running() && soc.powerCycles == 2 && !soc.firmware); }
    { Fault f; start(f); opd2404_wifi_link_suspend(); soc.trace.clear(); soc.ms = 0; fault.firmwareLost = true; const int r = opd2404_wifi_link_resume();
      expect("firmware lost: restart at once", r == 1 && running() && soc.powerCycles == 1 && soc.trainings == 2 && soc.ms < 500); }
    { Fault f; start(f); opd2404_wifi_link_suspend(); fault.chipDead = true; int r = opd2404_wifi_link_resume();
      expect("no link at all: off", r < 0 && dark() && soc.trainings == 7);
      fault.chipDead = false; soc.trainings = 0; r = opd2404_wifi_link_resume();
      expect("the next try works", r == 1 && running()); }
    { Fault f; start(f); opd2404_wifi_link_suspend(); fault.noPower = true; int r = opd2404_wifi_link_resume();
      expect("the domains do not come on: off", r < 0 && !soc.trainings && !opd2404_wifi_link_powered());
      fault.noPower = false; r = opd2404_wifi_link_resume();
      expect("the next try works", r == 1 && running()); }
    { Fault f; start(f); opd2404_wifi_link_suspend(); fault.silent = true; const int r = opd2404_wifi_link_resume();
      expect("the chip does not answer: off", r < 0 && dark()); }
    { Fault f; start(f); opd2404_wifi_link_suspend(); soc.reg[SMMU + 0x40020] = 0; soc.trainings = 0; const int r = opd2404_wifi_link_resume();
      expect("the chip's way to memory is gone: off", r < 0 && dark() && soc.trainings == 1); }
    { Fault f; start(f); char text[600]; opd2404_wifi_link_suspend(); opd2404_wifi_link_resume();
      const unsigned n = opd2404_wifi_power_report(text, sizeof(text));
      expect("report", n && strstr(text, "WiFi link: down=1 refused=0 l23=1") && strstr(text, "up=1 restarted=0 failed=0")); }
    printf("%d failed\n", failures);
    return failures != 0;
}
