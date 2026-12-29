// The gate of package/PadWifiRuntime.cpp: while the link is down for a sleep nobody touches the registers. The worker, the interrupt handler
// and a reader run in threads of their own; the registers are a page that is out of reach while the link has no power.
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <random>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

using event_t = void *;
enum { THREAD_UNINT, THREAD_WAITING, THREAD_AWAKENED, THREAD_CONTINUE_NULL, NSEC_PER_MSEC };
enum { NW_M3_AWAKE, NW_M3_SUSPENDED, NW_M3_BUSY };
static void die(const char *why) { (void)!write(1, why, __builtin_strlen(why)); (void)!write(1, "\n", 1); _exit(3); }
// XNU's wait queue, as far as it is used here.
static std::mutex lock; static std::condition_variable wakeup;
static std::map<event_t, unsigned> generations;
static thread_local event_t waiting; static thread_local unsigned seen, limit;
static int assert_wait_timeout(event_t event, int, unsigned ms, int) { std::lock_guard g(lock); waiting = event; seen = generations[event]; limit = ms; return THREAD_WAITING; }
static int current_thread() { return 0; }
static void clear_wait(int, int) { waiting = nullptr; }
static void thread_block(int) { std::unique_lock g(lock); const auto e = waiting; const auto s = seen; wakeup.wait_for(g, std::chrono::milliseconds(limit), [&] { return generations[e] != s; }); }
static void thread_wakeup(event_t event) { { std::lock_guard g(lock); ++generations[event]; } wakeup.notify_all(); }
static void IOSleep(unsigned ms) { std::this_thread::sleep_for(std::chrono::microseconds(ms * 20)); }

constexpr uint32_t kMsiAddrLo = 0x820, kMsiAddrHi = 0x824, kMsiEnable0 = 0x828, kMsiMask0 = 0x82c, kMsiStatus0 = 0x830, kMsiSpi = 141;
static struct { uint64_t iova = 0x98000000; } gArena;
static volatile uint32_t *gMsiDbi; static volatile uint32_t gMsiPending, gMsiCount, gMsiBits;
static bool gMsiLineAttached, gMsiAttached, gMsiStorm; static int gMsiAttachRc;
static unsigned runtimeStage = 4;
static std::atomic<bool> masked{true}, stop, linkOff;
static std::atomic<int> m3{NW_M3_AWAKE}, suspendResult, resumeResult;
static std::atomic<unsigned> steps, interrupts, reads, skipped;
extern "C" int nw_wifi_m3_state(void) { return m3; }
extern "C" void sheng_wifi_wake(void) {}
extern "C" int armcpu_spi_mask(uint32_t, bool on) { masked = on; return 0; }
extern "C" int armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *) { masked = false; return 0; }
template <class T> static bool PE_parse_boot_argn(const char *, T *, size_t) { return false; }
static void power(bool on) { if (mprotect(const_cast<uint32_t *>(gMsiDbi), 4096, on ? PROT_READ | PROT_WRITE : PROT_NONE)) die("mprotect"); }
extern "C" int opd2404_wifi_link_suspend(void) {
    if (suspendResult) return suspendResult;
    if (m3 != NW_M3_SUSPENDED) die("the link went without M3");
    power(false); linkOff = true; return 0;
}
extern "C" int opd2404_wifi_link_resume(void) {
    if (resumeResult < 0) return resumeResult;
    power(true); linkOff = false;
    for (unsigned at : {kMsiAddrLo, kMsiAddrHi, kMsiEnable0, kMsiMask0}) gMsiDbi[at / 4] = 0;   // the controller lost its power
    return resumeResult;
}
#include "gate.inc"

// A step of the worker and a report take time between two accesses, now and then much.
static void pause(unsigned count) { if (count % 4) std::this_thread::yield(); else std::this_thread::sleep_for(std::chrono::microseconds(150)); }

int main() {
    gMsiDbi = static_cast<uint32_t *>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    signal(SIGSEGV, [](int) { die("a register was touched without power"); });
    gMsiDbi[kMsiStatus0 / 4] = 1;       // something to report each time; without it the handler takes them for a storm
    msiProgramAndAttach();
    std::thread worker([] { while (!stop) { holdForLink(); gMsiDbi[0x100] = gMsiDbi[0x100] + 1; ++steps; pause(steps); gMsiDbi[0x100] = 0; } });
    // A line can still fire on another processor when it is masked: the handler runs regardless of the mask now and then.
    std::thread irq([] { std::mt19937 r(1); while (!stop) { if (!masked || r() % 8 == 0) { msiIrq(nullptr); ++interrupts; } std::this_thread::yield(); } });
    std::thread reader([] { while (!stop) { if (const LinkUse link; link.ok) { (void)gMsiDbi[0x200]; pause(++reads); (void)gMsiDbi[0x200]; } else ++skipped; } });
    std::mt19937 random(2);
    unsigned downs = 0, refusals = 0, failures = 0;
    for (unsigned i = 0; i < 1500; ++i) {
        const unsigned kind = random() % 8;
        m3 = kind == 0 ? NW_M3_AWAKE : NW_M3_SUSPENDED;
        suspendResult = kind == 1 ? -4 : 0;
        const int down = opd2404_wifi_link_sleep();
        if ((down != 0) != (kind <= 1)) die("the wrong answer to a sleep");
        if (!down) {
            ++downs;
            if (!masked) die("the interrupt is not masked");
            const unsigned before = steps;
            std::this_thread::sleep_for(std::chrono::microseconds(random() % 300));
            if (steps != before) die("the worker ran on");
            if (kind == 2) { resumeResult = -1; if (opd2404_wifi_link_wake() != -1 || !linkOff || !linkDown) die("a failed wake"); ++failures; }
            resumeResult = kind == 3;
            if (opd2404_wifi_link_wake() != (kind == 3)) die("the wrong answer to a wake");
        } else ++refusals;
        if (masked || gMsiDbi[kMsiAddrLo / 4] != 0x98000000 || gMsiDbi[kMsiEnable0 / 4] != 0xffffffff || gMsiDbi[kMsiMask0 / 4]) die("no interrupts afterwards");
        const unsigned before = steps;
        for (unsigned n = 0; steps == before; ++n) { if (n > 20000) die("the worker stays held"); std::this_thread::sleep_for(std::chrono::microseconds(50)); }
        if (opd2404_wifi_link_wake()) die("a wake without a sleep");
    }
    stop = true; worker.join(); irq.join(); reader.join();
    printf("gate: %u times down, %u refused, %u failed wakes; %u steps, %u interrupts, %u reads, %u refused reads\n", downs, refusals, failures,
           steps.load(), interrupts.load(), reads.load(), skipped.load());
    return !(downs && refusals && failures && skipped);
}
