// SPDX-License-Identifier: BSD-2-Clause-Patent
// The driver's own command path, queues, completion thread and reset (generated RootCommands.h, PadUfsMcq.inc, the asynchronous part of
// DirectUfsData.inc, PadUfsRecover.inc) with several threads against a made-up controller that stops answering again and again.
// Built and started by tests/test_pad_ufs_recover.py, which cuts AsyncPart.inc out of DirectUfsData.inc.
#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { fprintf (stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort (); } } while (0)

// ---- the kernel -------------------------------------------------------------------------------------------------------------
using IOReturn = int; using IOByteCount = uint64_t; using wait_result_t = int; using event_t = void *; using thread_t = void *; using addr64_t = uint64_t; using boolean_t = int;
enum : int { kIOReturnSuccess = 0, kIOReturnError = 1, kIOReturnBadArgument = 2, kIOReturnNotReady = 3, kIOReturnBusy = 4, kIOReturnIOError = 5, kIOReturnTimeout = 6, kIOReturnAborted = 7, KERN_SUCCESS = 0 };
enum { THREAD_UNINT, THREAD_AWAKENED, THREAD_CONTINUE_NULL, kMicrosecondScale = 1000, kMillisecondScale = 1000000, NSEC_PER_USEC = 1000 };
static uint64_t mach_absolute_time () { return static_cast<uint64_t> (std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now ().time_since_epoch ()).count ()); }
static void clock_interval_to_deadline (uint32_t n, uint32_t scale, uint64_t *out) { *out = mach_absolute_time () + uint64_t (n) * scale; }
static void absolutetime_to_nanoseconds (uint64_t t, uint64_t *ns) { *ns = t; }
static void IODelay (unsigned us) { if (us >= 50) std::this_thread::sleep_for (std::chrono::microseconds (us)); else { const uint64_t end = mach_absolute_time () + us * 1000; while (mach_absolute_time () < end) std::this_thread::yield (); } }
static void IOSleep (unsigned ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); }
static bool preemption_enabled () { return true; }
static thread_local int tSelf;
static thread_t current_thread () { return &tSelf; }
static std::mutex gEventLock; static std::condition_variable gEventCv; static std::map<event_t, uint64_t> gEvents;
static thread_local event_t tEvent; static thread_local uint64_t tSeen, tUntil;
static void assert_wait_timeout (event_t e, int, uint32_t n, uint32_t scale) { std::lock_guard<std::mutex> l (gEventLock); tEvent = e; tSeen = gEvents[e]; tUntil = mach_absolute_time () + uint64_t (n) * scale; }
static void thread_block (int) { std::unique_lock<std::mutex> l (gEventLock); while (gEvents[tEvent] == tSeen) { const uint64_t now = mach_absolute_time (); if (now >= tUntil) break; gEventCv.wait_for (l, std::chrono::nanoseconds (tUntil - now)); } }
static void clear_wait (thread_t, int) {}
static void thread_wakeup (event_t e) { { std::lock_guard<std::mutex> l (gEventLock); ++gEvents[e]; } gEventCv.notify_all (); }
static int kernel_thread_start (void (*f) (void *, wait_result_t), void *a, thread_t *t) { *t = nullptr; std::thread (f, a, 0).detach (); return KERN_SUCCESS; }
static void thread_deallocate (thread_t) {}
struct IOLock { std::mutex m; };
static IOLock *IOLockAlloc () { return new IOLock; }
static void IOLockLock (IOLock *l) { l->m.lock (); }
static bool IOLockTryLock (IOLock *l) { return l->m.try_lock (); }
static void IOLockUnlock (IOLock *l) { l->m.unlock (); }
static void IOLockSleep (IOLock *l, void *e, int) { assert_wait_timeout (e, 0, 1000000, NSEC_PER_USEC); l->m.unlock (); thread_block (0); l->m.lock (); }
static void IOLockWakeup (IOLock *, void *e, bool) { thread_wakeup (e); }
using IOSimpleLock = IOLock; using IOInterruptState = int;
static IOSimpleLock *IOSimpleLockAlloc () { return new IOLock; }
static int IOSimpleLockLockDisableInterrupt (IOSimpleLock *l) { l->m.lock (); return 0; }
static void IOSimpleLockUnlockEnableInterrupt (IOSimpleLock *l, int) { l->m.unlock (); }
static bool PE_parse_boot_argn (const char *, void *, unsigned) { return false; }
static bool gQuietLog = false;
static void IOLog (const char *f, ...) { if (gQuietLog) return; va_list a; va_start (a, f); vprintf (f, a); va_end (a); }
template <class T> struct OSSharedPtr {};
struct IOMemoryMap {};
struct IOBufferMemoryDescriptor {};
struct IOMemoryDescriptor { uint8_t *data; std::atomic<int> refs { 1 }; void retain () { ++refs; } void release () { --refs; } };
struct IOStorageCompletion { void *target; void (*action) (void *, void *, IOReturn, uint64_t); void *parameter; };

// ---- the hardware -----------------------------------------------------------------------------------------------------------
enum : uint64_t { UFS_HC_BASE = 0x1d84000, UFS_HC_SIZE = 0x3000, GCC_BASE = 0x100000 };
struct Hardware {
  std::mutex m;
  std::map<uint64_t, uint32_t> r;
  std::map<uint32_t, uint32_t> attr;
  std::map<uint32_t, std::vector<uint8_t>> flash, cache;   // by LBA
  uint32_t head[4] = {}, cqTail[4] = {};
  bool coreReset = false, linked = true, inited = true, hung = false, broken = false, quietEnd = false;
  bool attention = false, linkResets = false;     // the storage chip has a reset to report; it resets itself with every new link
  std::atomic<bool> masked { true }, stop { false }, forgets { false };   // forgets: the chip has lost writes on its own
  unsigned pins = 0, cores = 0;
  std::mt19937 rng { 1 };
  static constexpr uint64_t HC = UFS_HC_BASE, SQD = 0x1da5000, VS = 0x1da4000, CFG = UFS_HC_BASE + 0x20 * 0x200;
  Hardware () {
    r[HC + 0x00] = 0x7000001f | 1u << 24; r[HC + 0x04] = 0x0020010f; r[HC + 0x08] = 0x400; r[HC + 0x34] = 1; r[HC + 0x60] = 1; r[HC + 0xc0] = 300; r[HC + 0xe4] = 0x60000000; r[HC + 0xdc] = 0x84000001;
    r[0x01d80000 + 0x5a8] = 1; r[0x0f1df000] = 3;
    attr = { {0xd002, 1}, {0x9007, 1}, {0x15a8, 5}, {0x15a7, 5}, {0x1583, 5}, {0x1568, 5}, {0x1580, 2}, {0x1560, 2}, {0x156a, 2}, {0x1571, 0x11}, {0x1561, 2}, {0x1581, 2}, {0x41, 1} };
  }
  bool storage (uint64_t a) { return (a >= HC && a < HC + 0x7000) || (a >= VS && a < SQD + 0x2000); }
  uint32_t read (uint64_t a) {
    std::lock_guard<std::mutex> l (m);
    if (storage (a)) CHECK (!coreReset);     // on the tablet nothing answers such an access
    if (a == HC + 0x30) return linked ? 0x10f : 0x0e;
    if (a == VS + 8) { uint32_t v = 0; for (unsigned q = 0; q < 4; ++q) v |= (r[SQD + q * 0x100 + 0xc0] & 1) << q; return v; }
    return r[a];
  }
  void write (uint64_t a, uint32_t v) {
    std::lock_guard<std::mutex> l (m);
    if (storage (a)) CHECK (!coreReset);
    if (a == HC + 0x20) { r[a] &= ~v; return; }
    for (unsigned q = 0; q < 4; ++q) if (a == SQD + q * 0x100 + 0xc0) { r[a] &= ~v; return; }
    if (a == HC + 0x90) {
      const uint32_t id = r[HC + 0x94] >> 16;
      if (v == 1 || v == 3) r[HC + 0x9c] = attr[id]; else if (v == 2 || v == 4) attr[id] = r[HC + 0x9c]; else linked = !broken;
      if (v == 2 && id == 0x1571) r[HC + 0x20] |= 1u << 4;
      r[HC + 0x98] = v == 0x16 && broken;
      r[HC + 0x20] |= 1u << 10;
      return;
    }
    if (a == HC + 0x34 && !(v & 1)) linked = false;
    if (a == 0x01d80000 + 0x400 && (v & 1)) r[0x01d80000 + 0x5a8] = 1;
    if (a == GCC_BASE + 0x77000) {
      if ((v & 1) && !coreReset) {
        CHECK (masked && !(r[HC + 0x34] & 1));
        ++cores; hung = quietEnd = false; linked = false;
        if (linkResets) chipReset ();
        for (auto &x : r) if (storage (x.first) && x.first != HC && x.first != HC + 4 && x.first != HC + 8 && x.first != HC + 0xe4) x.second = 0;
        for (unsigned q = 0; q < 4; ++q) head[q] = cqTail[q] = 0;
        r[0x01d80000 + 0x5a8] = 0;
      }
      coreReset = v & 1;
    }
    if (a == 0x0f1df000 && !(v & 1) && (r[a] & 1)) { ++pins; chipReset (); inited = false; }
    r[a] = v;
  }
  void chipReset () { cache.clear (); attention = true; }     // what was not flushed is gone, and the next command is told so
  uint8_t *at (const uint32_t *w) { return reinterpret_cast<uint8_t *> (uint64_t (w[0]) | uint64_t (w[1]) << 32); }
  void execute (unsigned q) {
    const uint32_t *w = reinterpret_cast<uint32_t *> (uint64_t (r[CFG + q * 0x40 + 4]) | uint64_t (r[CFG + q * 0x40 + 8]) << 32) + head[q] * 8;
    uint8_t *u = at (w + 4), *rsp = u + 512;
    memset (rsp, 0, 64);
    rsp[2] = u[2]; rsp[3] = u[3];
    if (u[0] == 0x00) rsp[0] = 0x20;
    else if (u[0] == 0x16) { rsp[0] = 0x36; memcpy (rsp + 12, u + 12, 4); if (u[12] == 6 && u[13] == 1) inited = true; }
    else {
      CHECK (u[0] == 1 && inited);
      rsp[0] = 0x21;
      const uint8_t *c = u + 16;
      uint32_t lba = uint32_t (c[2]) << 24 | uint32_t (c[3]) << 16 | uint32_t (c[4]) << 8 | c[5], blocks = uint32_t (c[7]) << 8 | c[8];
      if (attention) { rsp[7] = 2; rsp[11] = 20; rsp[33] = 18; rsp[34] = 0x70; rsp[36] = 6; rsp[46] = 0x29; attention = false; }
      else if (c[0] == 0x35) { for (auto &x : cache) flash[x.first] = x.second; cache.clear (); }
      else if (c[0] == 0x28 || c[0] == 0x2a) {
        const uint32_t *prd = reinterpret_cast<uint32_t *> (u + 1024);
        uint8_t *data = at (prd);
        CHECK ((w[7] & 0xffff) == 1 && prd[3] + 1 == blocks * 4096);
        for (uint32_t i = 0; i < blocks; ++i) {
          if (c[0] == 0x2a) (c[1] & 8 ? flash : cache)[lba + i].assign (data + i * 4096, data + i * 4096 + 4096);
          else { auto f = cache.find (lba + i); if (f == cache.end ()) f = flash.find (lba + i);
                 if (f == flash.end () && forgets) { memset (data + i * 4096, 0, 4096); continue; }
                 CHECK (f != flash.end ()); memcpy (data + i * 4096, f->second.data (), 4096); }
          if (c[0] == 0x2a && (c[1] & 8)) cache.erase (lba + i);
        }
      } else CHECK (c[0] == 0);
    }
    uint8_t *cqe = reinterpret_cast<uint8_t *> (uint64_t (r[CFG + q * 0x40 + 0x24]) | uint64_t (r[CFG + q * 0x40 + 0x28]) << 32) + cqTail[q] * 32;
    memset (cqe, 0, 32);
    const uint64_t back = reinterpret_cast<uint64_t> (u) | q;
    memcpy (cqe, &back, 8);
    head[q] = (head[q] + 1) & 31; cqTail[q] = (cqTail[q] + 1) & 31;
    r[SQD + q * 0x100 + 0x84] = cqTail[q] * 32;
    if (!quietEnd) { r[SQD + q * 0x100 + 0xc0] |= 1; r[HC + 0x20] |= 1u << 20; }
  }
  void loop () {
    while (!stop) {
      bool did = false;
      for (unsigned q = 0; q < 4; ++q) {
        std::lock_guard<std::mutex> l (m);
        if (coreReset || hung || broken || !linked || !(r[HC + 0x34] & 1) || !(r[CFG + q * 0x40] >> 31) || !(r[HC + 0x300] & 1) || r[SQD + q * 0x100 + 4] / 32 == head[q]) continue;
        execute (q);
        did = true;
      }
      if (!did || rng () % 4 == 0) std::this_thread::sleep_for (std::chrono::microseconds (20));
    }
  }
};
static Hardware gHw;
static uint32_t read32 (uintptr_t base, unsigned offset) { return gHw.read (base + offset); }
static void write32 (uintptr_t base, unsigned offset, uint32_t value) { gHw.write (base + offset, value); }
static uintptr_t mapPhys (uint64_t phys, uint64_t, OSSharedPtr<IOMemoryMap> &) { return phys; }

// ---- what NativeUfs.cpp has before the included parts --------------------------------------------------------------------------
#include "RootDiagnostics.h"
static UfsRootDiagnostics gRootDiagnostic;
extern "C" { volatile uint64_t opd2404_ufs_unit_attentions = 0; volatile int opd2404_ufs_coherent_enable = 1, opd2404_ufs_async_enable = 1, opd2404_ufs_zerocopy_enable = 1;
             volatile uint64_t opd2404_ufs_async_ops = 0, opd2404_ufs_async_errs = 0, opd2404_ufs_async_rescues = 0, opd2404_ufs_fua_ops = 0; }
#include "PadUfsRetry.h"
#include "RootTransportLayout.h"
struct UfsHost { uintptr_t hc; uint8_t *virt; uint64_t phys; IOLock *lock; volatile bool ready, poisoned; };
static UfsHost gHost = {};
static IOReturn recordTransport (IOReturn result, uint32_t) { return result; }
static void cacheCivac (const void *, size_t) {}
static void cacheInvalidate (const void *, size_t) {}
static void hostWrite (unsigned offset, uint32_t value) { write32 (gHost.hc, offset, value); }
#include "TransferPoll.h"
#include "RootQueue.h"
static uint32_t hostCompletionCount (unsigned slot);
static bool hostInterruptMode (void);
static void hostWaitCompletion (unsigned slot, uint32_t seen, uint64_t started);
static void hostWaitDone (uint64_t) {}
static uint64_t hostDmaAddress (const void *va) { return reinterpret_cast<uint64_t> (va); }
#include "PadUfsGate.h"
#include "RootCommands.h"
constexpr uint32_t kUfsIrq = 297;
static volatile uint32_t gIrqCount = 0; static volatile bool gIrqMode = false; static volatile uint64_t native_ufs_irqs = 0, gSlotDoneAt[kSlots] = {};
static uint32_t hostCompletionCount (unsigned slot) { return __atomic_load_n (&gSlotGen[slot], __ATOMIC_ACQUIRE); }
static bool hostInterruptMode (void) { return gIrqMode && !gHostPanic; }
static void hostWaitCompletion (unsigned slot, uint32_t seen, uint64_t)
{
  assert_wait_timeout ((event_t) (uintptr_t) &gSlotGen[slot], THREAD_UNINT, 1000, NSEC_PER_USEC);
  if (hostCompletionCount (slot) == seen) thread_block (0);
}
static IOReturn armcpu_spi_mask (uint32_t, bool masked) { gHw.masked = masked; return kIOReturnSuccess; }
static IOBufferMemoryDescriptor *hostContiguous (uint32_t bytes, unsigned, bool, uint8_t **virt, uint64_t *phys)
{
  *virt = static_cast<uint8_t *> (aligned_alloc (16384, bytes < 16384 ? 16384 : bytes));
  memset (*virt, 0, bytes);
  *phys = reinterpret_cast<uint64_t> (*virt);
  return new IOBufferMemoryDescriptor;
}
#include "PadUfsMcq.inc"
struct PadSlotCrypto { bool enabled; uint8_t keyslot; uint64_t dun; };
static PadSlotCrypto gPadSlotCrypto[kSlots] = {};
struct PadIceSlotEntry { bool valid; uint8_t cipher, keyLen, dusize512, keyRaw[64]; };
static struct { bool ready; uintptr_t iceBase; IOLock *lock; uint32_t numKeyslots; PadIceSlotEntry slots[64]; } gPadIce = {};
static constexpr uint32_t kPadIceRegControl = 0, kPadIceRegBist = 0x70, kPadIceRegAdvCtrl = 0x1000;
static std::atomic<unsigned> gKeys { 0 };
static int64_t padUfsIceProgramSlotLocked (unsigned slot, const uint8_t *key, uint32_t, uint32_t, uint32_t) { CHECK (key[0] == slot + 1); ++gKeys; return 0; }
extern "C" void padIceApplyUtrd (unsigned, uint32_t[8]) {}
static void padUfsIceReleaseSlot (uint8_t) {}
static UfsPrd gPadSlotPrds[kSlots][kMaxPrds];
static uint64_t gStoreRegionFirst = 1000, gStoreRegionBlocks = 1 << 20;
static volatile uint64_t gPadUfsLastIoTick = 0, native_ufs_store_wr_ops, native_ufs_store_rd_ops, native_ufs_store_wr_ticks, native_ufs_store_rd_ticks;
static void storeAccount (volatile uint64_t *, volatile uint64_t *, uint64_t, char, uint32_t) {}
static bool padBuildBufferPrds (IOMemoryDescriptor *b, uint64_t, uint64_t bytes, bool, UfsPrd *prd, unsigned *count) { *prd = { reinterpret_cast<uint64_t> (b->data), static_cast<uint32_t> (bytes) }; *count = 1; return true; }
static bool padSlotTryTake (UfsSlot *out, uint32_t cap)
{
  IOLockLock (gSlotLock);
  const bool ok = gSlotFree && gSlotsBusy < cap;
  if (ok) { const unsigned i = static_cast<unsigned> (__builtin_ctz (gSlotFree)); gSlotFree &= ~(1U << i); ++gSlotsBusy; *out = ufsSlot (i); }
  IOLockUnlock (gSlotLock);
  return ok;
}
static constexpr uint32_t kPadReadTimeoutUs = 150000U, kPadWriteTimeoutUs = 150000U;    // instead of 10 and 15 s
static volatile bool gPadWbRestore = false;
static IOReturn testSync (void);
#define hostSyncCache testSync
#include "AsyncPart.inc"
#include "PadUfsRecover.inc"
static IOReturn testSync (void)
{
  bool pooled;
  const UfsSlot slot = hostSlotTake (&pooled);
  const uint8_t cdb[10] = { 0x35 };
  uint32_t scsi = 0;
  IOReturn status;
  for (unsigned attempt = 0;; ++attempt) { status = hostScsiDir (slot, 0, cdb, 10, 0, 0, kPadReadTimeoutUs, &scsi); if (!hostRetryable (status, scsi, attempt)) break; }
  hostSlotGive (slot, pooled);
  return status;
}

// ---- the load --------------------------------------------------------------------------------------------------------------
static IOReturn transfer (IOMemoryDescriptor *b, uint64_t rel, uint32_t blocks, bool write, bool fua, bool async)
{
  if (async) {
    struct Done { std::mutex m; std::condition_variable cv; bool done = false; IOReturn status = 0; } d;
    IOStorageCompletion c = { &d, [] (void *t, void *, IOReturn s, uint64_t) { Done &x = *static_cast<Done *> (t); std::lock_guard<std::mutex> l (x.m); CHECK (!x.done); x.done = true; x.status = s; x.cv.notify_all (); }, nullptr };
    if (padDataAsyncSubmit (b, rel, blocks, write, fua, nullptr, &c)) {
      std::unique_lock<std::mutex> l (d.m);
      CHECK (d.cv.wait_for (l, std::chrono::seconds (20), [&] { return d.done; }));      // nobody is forgotten
      return d.status;
    }
  }
  bool pooled;
  const UfsSlot slot = hostSlotTake (&pooled);
  const uint32_t lba = static_cast<uint32_t> (gStoreRegionFirst + rel);
  const uint8_t cdb[10] = { uint8_t (write ? 0x2a : 0x28), uint8_t (fua ? 8 : 0), uint8_t (lba >> 24), uint8_t (lba >> 16), uint8_t (lba >> 8), uint8_t (lba), 0, uint8_t (blocks >> 8), uint8_t (blocks), 0 };
  UfsPrd *prd = gPadSlotPrds[slot.index];
  *prd = { reinterpret_cast<uint64_t> (b->data), blocks * 4096 };
  uint32_t scsi = 0;
  IOReturn status;
  for (unsigned attempt = 0;; ++attempt) {
    status = hostScsiDir (slot, 0, cdb, 10, write ? 1U : 2U, blocks * 4096, kPadReadTimeoutUs, &scsi, prd, 1, kUfsExternalCache);
    if (!hostRetryable (status, scsi, attempt)) break;
  }
  hostSlotGive (slot, pooled);
  return status;
}
static std::atomic<bool> gStop { false }, gPauseWrites { false };
static std::atomic<uint64_t> gOps { 0 }, gErrors { 0 };
static void worker (unsigned id)
{
  std::mt19937 rng (id + 100);
  constexpr unsigned kArea = 64;
  std::vector<uint32_t> expect (kArea, 0);
  uint8_t *data = static_cast<uint8_t *> (aligned_alloc (4096, 4 * 4096));
  IOMemoryDescriptor b { data };
  while (!gStop) {
    const unsigned blocks = 1 + rng () % 4, at = rng () % (kArea - blocks), op = rng () % 16;
    const uint64_t rel = id * 1000 + at;
    IOReturn s = 0;
    if (op == 0) {
      s = testSync ();
      std::lock_guard<std::mutex> l (gHw.m);     // what a good flush covers is on the flash
      if (!s) for (unsigned i = 0; i < kArea; ++i) if (expect[i]) {
        const auto f = gHw.flash.find (static_cast<uint32_t> (gStoreRegionFirst + id * 1000 + i));
        CHECK (f != gHw.flash.end () && !memcmp (f->second.data (), &expect[i], 4));
      }
    }
    else if (op < 8 && !gPauseWrites) {
      const uint32_t tag = rng () | 1;
      for (unsigned i = 0; i < blocks * 1024; ++i) reinterpret_cast<uint32_t *> (data)[i] = tag + i;
      s = transfer (&b, rel, blocks, true, op == 1, op & 1);
      if (!s) for (unsigned i = 0; i < blocks; ++i) expect[at + i] = tag + i * 1024;
    } else {
      bool known = true;
      for (unsigned i = 0; i < blocks; ++i) known &= expect[at + i] != 0;
      if (!known) continue;
      memset (data, 0xee, blocks * 4096);
      s = transfer (&b, rel, blocks, false, false, op & 1);
      if (!s && !gHw.forgets) for (unsigned i = 0; i < blocks; ++i) for (unsigned k = 0; k < 1024; k += 341) CHECK (reinterpret_cast<uint32_t *> (data)[i * 1024 + k] == expect[at + i] + k);
    }
    if (s) { ++gErrors; if (gHost.poisoned) break; if (gPadUnsaved.lost) { CHECK (op < 8); continue; } CHECK (!"an error although the storage works"); }
    ++gOps;
    if (rng () % 64 == 0) (void) opd2404_ufs_reset_enabled ();
  }
  for (unsigned i = 0; i < 1000 && b.refs != 1; ++i) IOSleep (1);      // the driver lets go of it just after it has reported the end
  CHECK (b.refs == 1);
}

int main (int argc, char **argv)
{
  const unsigned seconds = argc > 1 ? static_cast<unsigned> (atoi (argv[1])) : 20;
  gHw.rng.seed (argc > 2 ? static_cast<unsigned> (atoi (argv[2])) : 1);
  setvbuf (stdout, nullptr, _IOLBF, 0);
  gHost.hc = mapPhys (UFS_HC_BASE, 0, gPadMcq.cfgMap);
  gHost.lock = IOLockAlloc ();
  uint8_t *mem = static_cast<uint8_t *> (aligned_alloc (4096, 32 * (4096 + 2048)));
  static uint8_t list[4096];
  for (unsigned s = 0; s < 32; ++s) hostSlotGeometry (s, list + 32 * s, s, mem + 2048 * s, reinterpret_cast<uint64_t> (mem) + 2048 * s, mem + 65536 + 4096 * s, reinterpret_cast<uint64_t> (mem) + 65536 + 4096 * s);
  gHost.virt = list; gHost.phys = 0x5000;
  hostSlotsInit (32, gHost.lock);
  gHost.ready = true; gIrqMode = true; gHw.masked = false;
  gPadIce.ready = true; gPadIce.iceBase = 0x1d88000; gPadIce.lock = IOLockAlloc (); gPadIce.numKeyslots = 64;
  for (unsigned s : { 0U, 3U }) { gPadIce.slots[s].valid = true; gPadIce.slots[s].keyRaw[0] = uint8_t (s + 1); }
  std::thread hardware ([] { gHw.loop (); });
  std::thread irq ([] {
    while (!gHw.stop) {
      bool now; { std::lock_guard<std::mutex> l (gHw.m); now = !gHw.masked && !gHw.coreReset && (gHw.r[gHw.HC + 0x20] & gHw.r[gHw.HC + 0x24]); }
      if (now) { PadUfsIrqGate gate; if (gate.open) (void) padMcqInterrupt (); } else std::this_thread::sleep_for (std::chrono::microseconds (10));
    }
  });
  padUfsMcqInit ();
  CHECK (padMcqActive ());
  padUfsAsyncInit ();
  padUfsRecoverInit ();
  for (unsigned i = 0; i < 1000 && !padUfsRecoverReady (); ++i) IOSleep (1);
  CHECK (padUfsRecoverReady ());
  std::vector<std::thread> workers;
  for (unsigned i = 0; i < 10; ++i) workers.emplace_back (worker, i);
  // Somebody who reads the statistics all the time.
  std::thread reader ([] { char text[1280]; while (!gStop) { (void) opd2404_ufs_mcq_report (text, sizeof (text)); (void) opd2404_ufs_reset_report (text, sizeof (text)); IOSleep (1); } });

  if (argc > 3) {     // The storage chip loses its cache: "chip" on its own, "link" when only the controller is reset.
    const bool link = !strcmp (argv[3], "link");
    IOSleep (300);
    CHECK (!gPadUnsaved.lost);
    { std::lock_guard<std::mutex> l (gHw.m); gHw.linkResets = link; }
    gHw.forgets = true;
    unsigned tries = 0;
    for (; tries < 200 && !gPadUnsaved.lost; ++tries) {
      gPadResetLimit = {};
      if (link) CHECK (opd2404_ufs_reset_trigger (2) == 0);
      else { std::lock_guard<std::mutex> l (gHw.m); gHw.chipReset (); }
      IOSleep (20);
    }
    CHECK (gPadUnsaved.lost && !gHost.poisoned);
    IOSleep (50);
    std::map<uint32_t, std::vector<uint8_t>> cache;
    { std::lock_guard<std::mutex> l (gHw.m); gHw.linkResets = false; cache = gHw.cache; }
    CHECK (testSync () == kIOReturnIOError);
    const uint64_t ops = gOps, errors = gErrors;
    IOSleep (200);
    CHECK (gOps > ops && gErrors > errors);      // reads go on, writes do not
    { std::lock_guard<std::mutex> l (gHw.m); CHECK (cache == gHw.cache); }
    gStop = true;
    for (auto &w : workers) w.join ();
    reader.join ();
    CHECK (!gPadAsyncInFlight);
    printf ("stopped writing after %u resets, ops=%llu errors=%llu\nok\n", tries, static_cast<unsigned long long> (gOps), static_cast<unsigned long long> (gErrors));
    fflush (stdout);
    _exit (0);
  }

  std::mt19937 rng (argc > 2 ? static_cast<unsigned> (atoi (argv[2])) : 7);
  const uint64_t end = mach_absolute_time () + seconds * 1000000000ULL;
  unsigned rounds = 0, asked = 0;
  while (mach_absolute_time () < end) {
    IOSleep (20 + rng () % 100);
    gPadResetLimit = {};
    if (rng () % 3 == 0) {       // commands end, but no interrupt says so
      { std::lock_guard<std::mutex> l (gHw.m); gHw.quietEnd = true; }
      IOSleep (rng () % 4);
    }
    const uint32_t before = gPadRecover.good;
    const unsigned kind = rng () % 5;
    if (kind == 4) {
      ++asked;
      CHECK (opd2404_ufs_reset_trigger (rng () % 2 ? 2 : 3) == 0);
    } else {
      if (kind == 3) { gPauseWrites = true; IOSleep (5); CHECK (testSync () == 0); CHECK (testSync () == 0); }      // nothing unsaved: the device is reset as well
      std::lock_guard<std::mutex> l (gHw.m);
      gHw.hung = true;
      if (kind == 1) gHw.r[gHw.HC + 0x20] |= 1u << 16;      // host controller fatal error
    }
    for (unsigned i = 0; i < 5000 && gPadRecover.good == before; ++i) IOSleep (1);
    CHECK (gPadRecover.good != before);
    gPauseWrites = false;
    ++rounds;
  }
  {   // A wish too many is refused and stops nothing.
    gPadResetLimit = {};
    for (unsigned i = 0; i < 3; ++i) CHECK (opd2404_ufs_reset_trigger (2) == 0);
    CHECK (opd2404_ufs_reset_trigger (2) == EAGAIN && !gHost.poisoned);
    const uint64_t ops = gOps;
    IOSleep (300);
    CHECK (gOps > ops);
  }
  char text[1280];
  (void) opd2404_ufs_reset_report (text, sizeof (text));
  printf ("%s\n", text);
  CHECK (!gErrors && !gHost.poisoned && !gPadUnsaved.lost && gPadRecover.good >= rounds && !gPadRecover.failed && gHw.pins && gHw.pins < gHw.cores && gKeys >= 2 * rounds);
  printf ("rounds=%u asked=%u resets=%u with device=%u ops=%llu\n", rounds, asked, gHw.cores, gHw.pins, static_cast<unsigned long long> (gOps));

  // A link that does not come back: every command ends with an error, soon, and the controller is off.
  gPadResetLimit = {};
  { std::lock_guard<std::mutex> l (gHw.m); gHw.broken = true; }
  const uint64_t t = mach_absolute_time ();
  for (auto &w : workers) w.join ();
  gStop = true;
  reader.join ();
  CHECK (gHost.poisoned && gPadRecover.failed == 1 && gErrors && !(gHw.read (gHw.HC + 0x34) & 1) && !gPadAsyncInFlight);
  printf ("stopped after %llu ms, errors=%llu\nok\n", static_cast<unsigned long long> ((mach_absolute_time () - t) / 1000000), static_cast<unsigned long long> (gErrors));
  gHw.stop = true;
  hardware.join (); irq.join ();
  fflush (stdout);
  _exit (0);
}
