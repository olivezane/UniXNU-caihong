// SPDX-License-Identifier: BSD-2-Clause-Patent
// Starts the OPD2404's audio DSP (ADSP) from the kernel. It runs the battery gauge and the PM8550B charger; PadPmicGlink.cpp talks
// to it. breezeczz's port has its own boot firmware load the DSP before XNU. A `fastboot boot` image has no such stage, so this does
// what Linux's qcom_q6v5_pas does. Adapted from UniXNU-sheng's AdspProbe.cpp (SM8550).
//
// Stock device tree: remoteproc-adsp@03000000 (qcom,pineapple-adsp-pas), PAS id 1 in adspslpi 0x9df00000 + 0x5280000 and the DSP's
// device tree, id 36, in q6_adsp_dtb 0x9de80000 + 0x80000; rails lcx and lmx held until the DSP hands over; AOSS load_state "adsp";
// SMEM 0x81d00000 + 0x200000 with TCSR mutex 3; SMP2P items 443 (in) and 429 (out), remote 2; IPCC 0x406000, LPASS client 3.
// Both carveouts are far below the window XNU manages (0x8c0000000 and up).
//
// One thread owns the whole sequence. It polls with sleeps and a deadline for each step; it attaches no interrupt.
//
// opd2404-adsp=0 off, 1 only report what the boot stages left, 2 (default) start the DSP and then the battery service.
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/c++/OSSharedPtr.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include "PadAdspFirmware.h"
#include "PadPlatformLock.h"
#include "PadQualcommScm.h"
#include "PadRpmhVote.h"
#include "QcomMdt.h"
#include "QcomQmp.h"
#include "QcomScm.h"
#include "QcomSmem.h"
#include "QcomSmp2p.h"

extern "C" void opd2404_pmic_glink_start(void);
extern "C" void opd2404_audio_driver_start(void);   // PadAudio.cpp, or nothing (pad_battery_nondirect_build.py)

namespace {
enum Stage { Idle, Mapped, Surveyed, Firmware, Smp2p, LoadState, Rails, DtbRunning, Loaded, Started, Ready, HandedOver };
constexpr uint64_t kSmem = 0x81d00000, kMutex = 0x1f43000, kIpcc = 0x406000, kAoss = 0xc300000;
constexpr uint32_t kSmemSize = 0x200000;
constexpr uint64_t kAdspBase = 0x9df00000, kAdspSize = 0x5280000, kDtbBase = 0x9de80000, kDtbSize = 0x80000;
constexpr uint32_t kPasAdsp = 1, kPasDtb = 36, kRemote = 2;
constexpr uint16_t kItemIn = 443, kItemOut = 429, kItemCrash = 423, kItemGlink = 478;
constexpr uint32_t kFatal = 1u << 0, kReady = 1u << 1, kHandover = 1u << 2;

struct State {
    int stage, error;
    int slaveAtBoot;          // the DSP's state word before we touch anything; -1: no item
    uint32_t slave, glink[4]; // glink: the transport's indices the boot stages left
    unsigned items, firmwareKiB, readyMs, qmp, votes;
    int64_t scm;
    uint64_t scmResult;
    char reason[80];
} g;

struct Window {
    OSSharedPtr<IOMemoryMap> map;
    volatile uint8_t *va = nullptr;
    bool open(uint64_t address, uint64_t size, IOOptionBits cache = kIOMapInhibitCache) {
        OSSharedPtr<IOMemoryDescriptor> memory(IOMemoryDescriptor::withPhysicalAddress(address, size, kIODirectionInOut), OSNoRetain);
        map = OSSharedPtr<IOMemoryMap>(memory ? memory->map(cache) : nullptr, OSNoRetain);
        va = map ? reinterpret_cast<volatile uint8_t *>(map->getVirtualAddress()) : nullptr;
        return va != nullptr;
    }
    volatile uint32_t *word(uint32_t at) const { return reinterpret_cast<volatile uint32_t *>(va + at); }
};
Window gSmemWindow, gMutexWindow, gIpccWindow, gAossWindow;
QcomSmem gSmem;
QcomSmemPartition gPart;
QcomSmp2p gPeer;

void barrier() { __asm__ volatile("dsb sy" ::: "memory"); }
void ring(uint32_t client, uint32_t signal) { barrier(); *gIpccWindow.word(QCOM_IPCC_SEND) = qcom_ipcc_id(client, signal); barrier(); }
void kickAop(void *) { ring(QCOM_IPCC_CLIENT_AOP, QCOM_IPCC_SIGNAL_GLINK_QMP); }
void kickDsp() { ring(QCOM_IPCC_CLIENT_LPASS, QCOM_IPCC_SIGNAL_SMP2P); }
bool fail(int stage, int error) { g.error = error; __atomic_store_n(&g.stage, -stage, __ATOMIC_RELEASE); return false; }
void reach(int stage) { __atomic_store_n(&g.stage, stage, __ATOMIC_RELEASE); }

// Checks done() every few milliseconds until it holds or ms pass.
template <typename Done> bool waitFor(uint32_t ms, Done done) {
    uint64_t deadline;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    while (!done()) {
        if (mach_absolute_time() >= deadline) return done();
        IOSleep(5);
    }
    return true;
}

volatile uint32_t *item(uint16_t id, uint32_t *size = nullptr) {
    uint32_t at = 0, bytes = 0;
    if (qcom_smem_find(&gSmem, &gPart, id, &at, &bytes) || (at & 3) || at > kSmemSize || bytes > kSmemSize - at) return nullptr;
    if (size) *size = bytes;
    return gSmemWindow.word(at);
}

int allocate(uint16_t id, uint32_t size) {
    bool locked = false;
    for (unsigned i = 0; i < 1000 && !locked; ++i) {
        *gMutexWindow.word(0) = 1;
        barrier();
        locked = *gMutexWindow.word(0) == 1;
        if (!locked) IODelay(10);
    }
    if (!locked) return -16;
    const int rc = qcom_smem_alloc(&gSmem, &gPart, id, size);
    barrier();
    *gMutexWindow.word(0) = 0;
    barrier();
    return rc == QcomSmemExists ? 0 : rc;
}

void readReason() {
    QcomSmemPartition global;
    uint32_t at = 0, size = 0;
    if (qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &global) ||
        qcom_smem_find(&gSmem, &global, kItemCrash, &at, &size) || at > kSmemSize || size > kSmemSize - at) return;
    unsigned n = 0;
    for (; n < sizeof(g.reason) - 1 && n < size; ++n) {
        const char c = static_cast<char>(gSmemWindow.va[at + n]);
        if (!c) break;
        g.reason[n] = c >= 32 && c < 127 ? c : '.';
    }
    g.reason[n] = 0;
}

// Reads only.
void survey() {
    constexpr uint16_t ids[] = {kItemIn, kItemOut, kItemGlink, 479, 480};
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) if (item(ids[i])) g.items |= 1u << i;
    g.slaveAtBoot = -1;
    if (auto *in = item(kItemIn)) {
        QcomSmp2p view{};
        view.in = in;
        view.remote_pid = kRemote;
        const int index = qcom_smp2p_check_in(in, 0, kRemote) ? -1 : qcom_smp2p_find_in(&view, "slave-kernel");
        if (index >= 0) g.slaveAtBoot = static_cast<int>(qcom_smp2p_in_value(&view, index));
    }
    uint32_t size = 0;
    if (auto *d = item(kItemGlink, &size)) if (size >= 16) for (unsigned i = 0; i < 4; ++i) g.glink[i] = d[i];
    readReason();
}

bool secure(uint32_t command, uint32_t arguments, uint64_t a, uint64_t b = 0, uint64_t c = 0) {
    const auto r = padScmCall(qcom_scm_fn(QCOM_SCM_SVC_PIL, command), arguments, a, b, c);
    g.scm = r.transport;
    g.scmResult = r.result;
    return r.transport == 0 && r.result == 0;
}
bool authenticateAndStart(uint32_t pas) { return secure(QCOM_SCM_PAS_AUTH_AND_RESET, qcom_scm_args(1, 0, 0, 0), pas); }
void shutdown(uint32_t pas) {
    // The report keeps the result of the call that failed.
    const auto transport = g.scm;
    const auto result = g.scmResult;
    secure(QCOM_SCM_PAS_SHUTDOWN, qcom_scm_args(1, 0, 0, 0), pas);
    g.scm = transport;
    g.scmResult = result;
}

void cleanToMemory(const void *start, size_t length) {
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    const uintptr_t line = static_cast<uintptr_t>(4) << ((ctr >> 16) & 15), end = reinterpret_cast<uintptr_t>(start) + length;
    for (uintptr_t a = reinterpret_cast<uintptr_t>(start) & ~(line - 1); a < end; a += line)
        __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    barrier();
}

struct Image {
    PadAdspFirmware *file;
    uint64_t size;
    QcomMdtImage mdt;
    IOBufferMemoryDescriptor *metadata;
} gDtb, gAdsp;  // static: each holds a segment table too large for the stack

int readImage(void *context, uint64_t offset, void *to, size_t length) {
    return pad_adsp_fw_read(static_cast<PadAdspFirmware *>(context), offset, to, length);
}
int openImage(Image &image, const char *name) {
    const int rc = pad_adsp_fw_open(name, &image.file, &image.size);
    if (rc) return rc;
    const int parsed = qcom_mdt_parse(&image.mdt, image.size, readImage, image.file);
    return parsed ? 1000 - parsed : 0;
}
void closeImage(Image &image) {
    if (image.file) pad_adsp_fw_close(image.file);
    if (image.metadata) { image.metadata->complete(); image.metadata->release(); }
    image.file = nullptr;
    image.metadata = nullptr;
}
// Hands the signed headers to the secure world, then the image's place in memory.
int describeImage(Image &image, uint32_t pas, uint64_t base, uint64_t room) {
    const uint64_t bytes = qcom_mdt_metadata_size(&image.mdt);
    if (!bytes || bytes > 1024 * 1024) return -7;
    if (qcom_mdt_span(&image.mdt) > room) return -8;
    image.metadata = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous), bytes, 0xffffff000ull);
    if (!image.metadata) return -12;
    if (image.metadata->prepare() != kIOReturnSuccess) { image.metadata->release(); image.metadata = nullptr; return -12; }
    auto *va = static_cast<uint8_t *>(image.metadata->getBytesNoCopy());
    if (qcom_mdt_metadata(&image.mdt, readImage, image.file, va, bytes)) return -5;
    cleanToMemory(va, bytes);
    IOByteCount run = 0;
    const uint64_t physical = image.metadata->getPhysicalSegment(0, &run, kIOMemoryMapperNone);
    if (!physical || run < bytes) return -14;
    if (!secure(QCOM_SCM_PAS_INIT_IMAGE, qcom_scm_args(2, QCOM_SCM_VAL, QCOM_SCM_RW, 0), pas, physical)) return -1;
    if (image.mdt.relocatable &&
        !secure(QCOM_SCM_PAS_MEM_SETUP, qcom_scm_args(3, 0, 0, 0), pas, base, qcom_mdt_span(&image.mdt))) return -2;
    return 0;
}
int loadImage(Image &image, uint64_t base, uint64_t room) {
    Window region;
    if (!region.open(base, room, kIOMapWriteCombineCache)) return -12;
    constexpr size_t kChunk = 256 * 1024;
    auto *bounce = static_cast<uint8_t *>(IOMallocData(kChunk));
    int rc = bounce ? 0 : -12;
    for (unsigned i = 0; !rc && i < image.mdt.count; ++i) {
        const auto &s = image.mdt.segment[i];
        uint64_t at = 0;
        if (!s.load) continue;
        // qcom_mdt_place checks the segment's memory size against the region.
        if (s.file_size > s.memory_size || qcom_mdt_place(&image.mdt, i, base, room, &at)) { rc = -7; break; }
        auto *to = const_cast<uint8_t *>(region.va) + at;
        for (uint64_t done = 0; !rc && done < s.file_size;) {
            const size_t n = s.file_size - done < kChunk ? static_cast<size_t>(s.file_size - done) : kChunk;
            if (pad_adsp_fw_read(image.file, s.file_offset + done, bounce, n)) { rc = -5; break; }
            memcpy(to + done, bounce, n);
            done += n;
        }
        if (!rc && s.memory_size > s.file_size) bzero(to + s.file_size, static_cast<size_t>(s.memory_size - s.file_size));
    }
    barrier();
    if (bounce) IOFreeData(bounce, kChunk);
    return rc;
}

// The UFS driver may start after this thread: a few tries with growing pauses, about a minute in all.
int openFirmware() {
    constexpr uint32_t pauses[] = {1, 2, 4, 8, 16, 30};
    for (unsigned i = 0;; ++i) {
        int rc = openImage(gDtb, "adsp_dtb");
        if (!rc) rc = openImage(gAdsp, "adsp");
        if (!rc) return 0;
        closeImage(gDtb);
        closeImage(gAdsp);
        if (rc != ENXIO || i == sizeof(pauses) / sizeof(pauses[0])) return rc;
        IOSleep(pauses[i] * 1000);
    }
}

// Tells the always-on processor that the DSP is about to run.
int announce() {
    // The GPU sends its ACD request through the same mailbox (PadA750HfiStartup.inc).
    PadPlatformGuard guard(PadPlatformResource::Aoss);
    if (!guard) return -12;
    QcomQmp qmp;
    qcom_qmp_init(&qmp, gAossWindow.word(0), 0x400, kickAop, nullptr);
    int rc = waitFor(1000, [&] { return qcom_qmp_step(&qmp) == QcomQmpOpen || qmp.state < 0; }) && qmp.state == QcomQmpOpen ? 0 : -60;
    if (!rc && qcom_qmp_send(&qmp, "{class: image, res: load_state, name: adsp, val: on}") != QcomQmpSending) rc = -16;
    if (!rc && !waitFor(1000, [&] { return qcom_qmp_step(&qmp) == QcomQmpOpen; })) {
        qcom_qmp_abandon(&qmp);
        rc = -61;
    }
    g.qmp = static_cast<unsigned>(qmp.state) & 0xff;
    return rc;
}

// Both rails at their highest level while the DSP boots, then nominal (256), not off: this overwrites the boot stages' vote of the same
// RSC, and no other driver here votes for these rails, which also feed other hardware.
bool vote(bool boot) {
    const uint32_t level = boot ? UINT32_MAX : 256;
    Opd2404RpmhInfo lcx, lmx;
    if (!opd2404_rpmh_lookup("lcx.lvl", &lcx) || !opd2404_rpmh_lookup("lmx.lvl", &lmx) || !lcx.level_count || !lmx.level_count) return false;
    const uint32_t addresses[] = {lcx.address, lmx.address};
    const uint32_t levels[] = {opd2404_rpmh_arc_index(&lcx, level), opd2404_rpmh_arc_index(&lmx, level)};
    g.votes = levels[0] | levels[1] << 8;
    // The channel is shared with the CPU governor; a refused request means it was busy.
    for (unsigned i = 0; i < 20; ++i) {
        if (opd2404_rpmh_send(OPD2404_RPMH_CLIENT_ADSP, addresses, levels, 2)) return true;
        IOSleep(5);
    }
    return false;
}

bool observeDsp(uint32_t bits) {
    if (!gPeer.in) gPeer.in = item(kItemIn);
    if (!gPeer.in) return false;
    uint32_t value = 0, changed = 0;
    if (qcom_smp2p_service(&gPeer, "slave-kernel", &value, &changed)) kickDsp();
    g.slave = value;
    return (value & bits) != 0;
}

bool start() {
    // A boot stage already started the DSP: a second load would fault it, so only the battery service is started.
    if (g.slaveAtBoot > 0 && (g.slaveAtBoot & kReady) && !(g.slaveAtBoot & kFatal)) { g.slave = static_cast<uint32_t>(g.slaveAtBoot); return true; }
    if (g.slaveAtBoot > 0) return fail(Firmware, -EALREADY);
    int rc = openFirmware();
    if (rc) return fail(Firmware, rc);
    g.firmwareKiB = static_cast<unsigned>(gAdsp.size >> 10);
    reach(Firmware);

    // Our state item must exist before the DSP looks for it.
    if ((rc = allocate(kItemOut, QCOM_SMP2P_ITEM_BYTES))) return fail(Smp2p, rc);
    uint32_t size = 0;
    auto *out = item(kItemOut, &size);
    if (!out || size < QCOM_SMP2P_ITEM_BYTES) return fail(Smp2p, -2);
    qcom_smp2p_init_out(&gPeer, out, 0, kRemote);
    qcom_smp2p_add_entry(&gPeer, "master-kernel");
    // A boot stage's session leaves its indices behind; the DSP is stopped, so both sides begin at zero.
    if (auto *d = item(kItemGlink, &size)) if (size >= 16) for (unsigned i = 0; i < 4; ++i) d[i] = 0;
    kickDsp();
    reach(Smp2p);

    if ((rc = announce())) return fail(LoadState, rc);
    reach(LoadState);
    if (!vote(true)) return fail(Rails, -EIO);
    reach(Rails);

    if ((rc = describeImage(gDtb, kPasDtb, kDtbBase, kDtbSize)) || (rc = loadImage(gDtb, kDtbBase, kDtbSize)) ||
        (rc = authenticateAndStart(kPasDtb) ? 0 : -3)) {
        shutdown(kPasDtb);
        vote(false);
        return fail(DtbRunning, rc);
    }
    reach(DtbRunning);
    if ((rc = describeImage(gAdsp, kPasAdsp, kAdspBase, kAdspSize)) || (rc = loadImage(gAdsp, kAdspBase, kAdspSize))) {
        shutdown(kPasAdsp);
        shutdown(kPasDtb);
        vote(false);
        return fail(Loaded, rc);
    }
    reach(Loaded);
    const uint64_t began = mach_absolute_time();
    if (!authenticateAndStart(kPasAdsp)) {
        shutdown(kPasAdsp);
        shutdown(kPasDtb);
        vote(false);
        return fail(Started, -3);
    }
    reach(Started);
    const bool answered = waitFor(5000, [] { return observeDsp(kReady | kFatal); });
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - began, &ns);
    g.readyMs = static_cast<unsigned>(ns / 1000000);
    if (!answered || (g.slave & kFatal)) {
        readReason();
        shutdown(kPasAdsp);
        shutdown(kPasDtb);
        vote(false);
        return fail(Ready, answered ? -5 : -60);
    }
    reach(Ready);
    return true;
}

void worker(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "caihong-adsp");
    unsigned mode = 2;
    PE_parse_boot_argn("opd2404-adsp", &mode, sizeof(mode));
    if (mode) {
        if (!gSmemWindow.open(kSmem, kSmemSize) || !gMutexWindow.open(kMutex, 0x1000) || !gIpccWindow.open(kIpcc, 0x1000) ||
            !gAossWindow.open(kAoss, 0x400)) {
            fail(Mapped, -12);
        } else {
            reach(Mapped);
            gSmem = {gSmemWindow.va, kSmemSize};
            const int rc = qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_APPS, kRemote, &gPart);
            if (rc) {
                fail(Surveyed, rc);
            } else {
                survey();
                reach(Surveyed);
                const bool running = mode >= 2 && start();
                closeImage(gDtb);
                closeImage(gAdsp);
                if (running) {
                    // The DSP takes over its rails. Without that word the votes stay.
                    // (Stage stays at Surveyed when a boot stage had started it.)
                    if (g.stage == Ready && waitFor(5000, [] { return observeDsp(kHandover); }) && vote(false)) reach(HandedOver);
                    // From here PadPmicGlink.cpp owns the state items.
                    opd2404_pmic_glink_start();
                    // The speakers need the running DSP, so they start here and not from PadLegacyDisplay.cpp.
                    opd2404_audio_driver_start();
                }
            }
        }
    }
    thread_terminate(current_thread());
}
}  // namespace

// PadLegacyDisplay.cpp starts the charger through this name.
// Called by PadLegacyDisplay.cpp at display start. The audio driver needs the running DSP, so the thread above starts it instead.
extern "C" void opd2404_audio_start(void) {}

extern "C" void opd2404_charger_start(void) {
    static unsigned started;
    unsigned initial = 0;
    if (!__atomic_compare_exchange_n(&started, &initial, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else fail(Mapped, -7);
}

extern "C" unsigned opd2404_adsp_report(char *out, size_t room) {
    const int n = snprintf(out, room, "OPD2404 adsp: stage=%d err=%d slave=%x boot=%d items=%x glink=%u,%u,%u,%u fw=%uK/%s ready=%ums qmp=%u "
        "votes=%x scm=%lld/%llx reason='%s'\n", __atomic_load_n(&g.stage, __ATOMIC_ACQUIRE), g.error, g.slave, g.slaveAtBoot, g.items,
        g.glink[0], g.glink[1], g.glink[2], g.glink[3], g.firmwareKiB, pad_adsp_fw_partition(), g.readyMs, g.qmp, g.votes,
        static_cast<long long>(g.scm), static_cast<unsigned long long>(g.scmResult), g.reason);
    return n > 0 && static_cast<size_t>(n) < room ? static_cast<unsigned>(n) : 0;
}
