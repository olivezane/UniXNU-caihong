// SPDX-License-Identifier: BSD-2-Clause-Patent
// Resets the UFS controller when a command gets no answer or the controller reports a fatal error, and sends the commands that it forgot
// again. The steps are in PadUfsReset.h, who may touch the registers meanwhile in PadUfsGate.h. Included after DirectUfsData.inc.
//
// One thread does it. It needs the queues of PadUfsMcq.inc, the interrupt and a complete snapshot of the working link; without them, with
// hw.opd2404_ufs_reset_control = 0, in a panic and when the reset does not help, the storage is stopped as before.

struct PadUfsResetPort {
  OSSharedPtr<IOMemoryMap> phyMap, gccMap, pinMap;
  uintptr_t phyBase = 0, gccBase = 0, pinBase = 0;
  uint32_t hc (uint32_t offset) { return read32 (gHost.hc, offset); }
  void hc (uint32_t offset, uint32_t value) { hostWrite (offset, value); }
  uint32_t phy (uint32_t offset) { return read32 (phyBase, offset); }
  void phy (uint32_t offset, uint32_t value) { bit (phyBase, offset, 0xffffffffU, value); }
  void wait (uint32_t us) { if (us >= 1000U) IOSleep (us / 1000U); else IODelay (us); }
  void core (bool asserted) { bit (gccBase, 0, 1U, asserted ? 1U : 0U); }     // 0x177000 bit 0
  void device (bool asserted) { bit (pinBase, 0, 1U, asserted ? 0U : 1U); }   // GPIO 210, active low
  void quiet ();
  bool crypto ();
  bool queues ();
  bool nop ();
  bool deviceInit ();
  bool unitReady ();
  static void bit (uintptr_t base, uint32_t offset, uint32_t mask, uint32_t value)
  {
    const uint32_t old = mask == 0xffffffffU ? 0U : read32 (base, offset) & ~mask;
    __asm__ volatile ("dsb sy" ::: "memory");
    write32 (base, offset, old | value);
    (void) read32 (base, offset);
    __asm__ volatile ("dsb sy" ::: "memory");
  }
};
static PadUfsResetPort gPadResetPort;
[[clang::require_constant_initialization]] static PadUfsReset::Machine<PadUfsResetPort> gPadReset (gPadResetPort);
static PadUfsReset::Limit gPadResetLimit;

enum : uint32_t { kPadResetNoAnswer = 1, kPadResetFatal = 2, kPadResetAsked = 3, kPadResetAskedPin = 4 };
static const char *const kPadResetReasons[] = { "-", "no answer", "controller error", "asked", "asked with device" };
struct PadUfsRecoverState {
  volatile bool off, started;
  volatile uint32_t generation;   // resets that ended
  volatile uint32_t wanted;       // generation + 1 of the reset that is asked for
  volatile uint32_t reason;
  uint32_t good, failed, refused, resentSync, resentAsync;
  uint32_t lastReason, lastTries, lastStep, lastCode, lastMs, lastLost, status, host, uic[5];
  bool lastPin, lastUnsaved;
};
static PadUfsRecoverState gPadRecover = {};

static bool padUfsRecoverReady (void)
{
  return !gPadRecover.off && gPadRecover.started && gPadReset.snap.complete && padMcqActive () && hostInterruptMode () && gHost.ready &&
         !gHost.poisoned && !gHostPanic && gSlotCount > 1U;
}

// True when a reset is on its way (or running already), so that the caller only has to wait for it.
static bool padUfsRecoverRequest (uint32_t reason, uint32_t generation)
{
  if (__atomic_load_n (&gPadGateClosed, __ATOMIC_ACQUIRE)) return true;
  if (!padUfsRecoverReady ()) return false;
  uint32_t none = 0;
  if (__atomic_compare_exchange_n (&gPadRecover.reason, &none, reason, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
    __atomic_store_n (&gPadRecover.wanted, generation + 1U, __ATOMIC_RELEASE);
    thread_wakeup ((event_t) (uintptr_t) &gPadRecover.wanted);
  }
  return true;
}

static uint32_t padUfsRecoverGeneration (void) { return __atomic_load_n (&gPadRecover.generation, __ATOMIC_ACQUIRE); }

static void padUfsRecoverSleep (const volatile void *event, uint32_t us)
{
  assert_wait_timeout ((event_t) (uintptr_t) event, THREAD_UNINT, us, NSEC_PER_USEC);
  thread_block (THREAD_CONTINUE_NULL);
}

extern "C" int padUfsRecover (unsigned slot)
{
  if (padUfsResetOwner ()) return -1;
  if (slot >= kSlots || gHostPanic || !preemption_enabled ()) return 0;
  const uint32_t bit = 1U << slot, generation = __atomic_load_n (&gPadRecover.generation, __ATOMIC_ACQUIRE);
  if (!(__atomic_load_n (&gPadLostMask, __ATOMIC_ACQUIRE) & bit)) {
    uint32_t reason = kPadResetNoAnswer;
    {
      PadUfsRegsGate gate (slot);
      if (gate.open && (read32 (gHost.hc, 0x20) & kUfsFatalStatus)) reason = kPadResetFatal;
    }
    if (!padUfsRecoverRequest (reason, generation)) return 0;
    while (__atomic_load_n (&gPadRecover.generation, __ATOMIC_ACQUIRE) == generation) {
      if (gHostPanic) return 0;
      padUfsRecoverSleep (&gPadRecover.generation, 10000);
    }
  }
  const bool lost = (__atomic_fetch_and (&gPadLostMask, ~bit, __ATOMIC_ACQ_REL) & bit) != 0U;
  return gHost.poisoned ? 0 : lost ? 2 : 1;
}

extern "C" bool padUfsIssueWait (unsigned slot)
{
  for (;;) {
    if (gHostPanic || !preemption_enabled ()) return false;
    padUfsRecoverSleep (&gPadGateClosed, 10000);
    if (padUfsGateEnter (slot, &gPadGateClosed)) return true;
  }
}

void PadUfsResetPort::quiet ()
{
  __atomic_store_n (&gPadGateIrqOff, true, __ATOMIC_SEQ_CST);
  (void) armcpu_spi_mask (kUfsIrq, true);
  while (__atomic_load_n (&gPadGateUse[kPadGateIrq].count, __ATOMIC_SEQ_CST)) IODelay (1);
}

// ufs_qcom_ice_enable (0xff74), then the keys as blk_crypto_reprogram_all_keys does in ufshcd_crypto_enable.
bool PadUfsResetPort::crypto ()
{
  if (!gPadIce.ready) return true;
  const uintptr_t ice = gPadIce.iceBase;
  bit (ice, kPadIceRegControl, 1U, 1U);
  bit (ice, kPadIceRegAdvCtrl, 0xf000U, 0xf000U);
  IODelay (5);
  bit (ice, kPadIceRegAdvCtrl, 0x0d80f100U, 0x0d80f100U);
  IODelay (5);
  for (unsigned tries = 0; read32 (ice, kPadIceRegBist) >> 28; ++tries) {
    if (tries >= 100U) return false;
    IODelay (50);
  }
  if (read32 (ice, kPadIceRegBist)) return false;
  bool good = true;
  IOLockLock (gPadIce.lock);
  for (unsigned s = 0; s < gPadIce.numKeyslots; ++s) {
    const PadIceSlotEntry &e = gPadIce.slots[s];
    if (e.valid && padUfsIceProgramSlotLocked (s, e.keyRaw, e.keyLen, e.cipher, e.dusize512) != 0) good = false;
  }
  IOLockUnlock (gPadIce.lock);
  return good;
}

// ufshcd_make_hba_operational, then ufshcd_config_mcq.
bool PadUfsResetPort::queues ()
{
  const uint64_t list = gUtrlPhys ? gUtrlPhys : gHost.phys;
  hc (0x50, static_cast<uint32_t> (list));
  hc (0x54, static_cast<uint32_t> (list >> 32));
  if ((hc (0x30) & 0xeU) != 0xeU) return false;
  __atomic_store_n (&gPadMcq.activeMask, 0U, __ATOMIC_RELEASE);
  bzero (gPadMcq.ringVirt, 16384);
  cacheCivac (gPadMcq.ringVirt, 16384);
  for (unsigned i = 0; i < kPadMcqQueues; ++i) gPadMcq.q[i].sqTail = gPadMcq.q[i].cqHead = 0;
  padMcqProgram ();
  hc (0x20, 0xffffffffU);
  __atomic_store_n (&gPadGateIrqOff, false, __ATOMIC_SEQ_CST);
  hc (0x24, 1U << 20);
  return armcpu_spi_mask (kUfsIrq, false) == kIOReturnSuccess;
}

// The reset's own commands use the slot that is kept for the panic path: the others belong to commands that wait.
static bool padResetUpiu (uint8_t type, uint8_t function, uint8_t opcode, uint8_t idn, uint32_t timeoutUs, uint8_t *value)
{
  const UfsSlot slot = ufsSlot (gSlotCount - 1U);
  gPadSlotCrypto[slot.index].enabled = false;
  if (!hostClearUcd (slot)) return false;
  const uint8_t tag = static_cast<uint8_t> (slot.entry);
  slot.ucd[0] = type; slot.ucd[3] = tag; slot.ucd[5] = function; slot.ucd[12] = opcode; slot.ucd[13] = idn;
  uint32_t ocs = 0xf;
  if (hostSubmit (slot, 0, 0, timeoutUs, &ocs) != kIOReturnSuccess ||
      hostResponseHeader (slot, type | 0x20U, 0, tag) != kIOReturnSuccess) return false;
  const uint8_t *rsp = slot.ucd + kRspOffset;
  if (rsp[6]) return false;
  if (value) *value = rsp[23];
  return true;
}
// ufshcd_verify_dev_init: up to ten times.
bool PadUfsResetPort::nop ()
{
  for (unsigned tries = 0; tries < 10; ++tries) if (padResetUpiu (0x00, 0, 0, 0, 200000U, nullptr)) return true;
  return false;
}
// ufshcd_complete_dev_init: fDeviceInit, then up to 1.5 s until the device clears it.
bool PadUfsResetPort::deviceInit ()
{
  bool sent = false;
  for (unsigned tries = 0; tries < 3 && !sent; ++tries) sent = padResetUpiu (0x16, 0x81, 0x06, 0x01, 1500000U, nullptr);
  uint64_t deadline;
  clock_interval_to_deadline (1500, kMillisecondScale, &deadline);
  while (sent) {
    uint8_t busy = 1;
    if (!padResetUpiu (0x16, 0x01, 0x05, 0x01, 1500000U, &busy)) return false;
    if (!busy) return true;
    if (mach_absolute_time () >= deadline) return false;
    IOSleep (1);
  }
  return false;
}
bool PadUfsResetPort::unitReady ()
{
  const UfsSlot slot = ufsSlot (gSlotCount - 1U);
  for (unsigned tries = 0; tries < 20; ++tries) {
    const uint8_t cdb[6] = {};
    uint32_t scsi = 0;
    if (hostScsiDir (slot, 0, cdb, 6, 0, 0, 200000U, &scsi) == kIOReturnSuccess) return true;
    if (PadUfsRetry::attention (scsi)) __atomic_fetch_add (&opd2404_ufs_unit_attentions, 1, __ATOMIC_RELAXED);
    else IOSleep (10);
  }
  return false;
}

static void padUfsResetOpen (void)
{
  __atomic_store_n (&gPadRecover.reason, 0U, __ATOMIC_RELEASE);
  // In this order: who still sees the gate closed has the old generation in his hand and waits for the new one.
  __atomic_store_n (&gPadGateClosed, false, __ATOMIC_SEQ_CST);
  __atomic_add_fetch (&gPadRecover.generation, 1U, __ATOMIC_ACQ_REL);
  thread_wakeup ((event_t) (uintptr_t) &gPadGateClosed);
  thread_wakeup ((event_t) (uintptr_t) &gPadRecover.generation);
}

static void padUfsResetRun (uint32_t reason)
{
  uint64_t ns = 0;
  const uint64_t started = mach_absolute_time ();
  absolutetime_to_nanoseconds (started, &ns);
  const bool asked = reason >= kPadResetAsked, allowed = gPadResetLimit.allow (ns / 1000000ULL);
  if (asked && !allowed) {      // the storage works: a wish too many must not stop it
    ++gPadRecover.refused;
    padUfsResetOpen ();
    return;
  }
  __atomic_store_n (&gPadGateClosed, true, __ATOMIC_SEQ_CST);
  // Everybody inside only writes one command or reads a few registers.
  bool alone = false;
  for (unsigned tries = 0; tries < 2000U && !alone; ++tries) {
    alone = true;
    for (unsigned i = 0; i <= kPadGateShared; ++i) if (__atomic_load_n (&gPadGateUse[i].count, __ATOMIC_SEQ_CST)) alone = false;
    if (!alone) IOSleep (1);
  }
  if (asked && !alone) {
    ++gPadRecover.refused;
    padUfsResetOpen ();
    return;
  }
  gPadResetPort.quiet ();
  PadUfsRecoverState &r = gPadRecover;
  r.lastReason = reason; r.lastTries = 0; r.lastPin = false;
  r.status = read32 (gHost.hc, 0x20);
  r.host = read32 (gHost.hc, 0x30);
  for (unsigned i = 0; i < 5; ++i) r.uic[i] = read32 (gHost.hc, 0x38 + 4 * i);
  // What did end is taken over, whether or not its interrupt came. Then the rest is known to be lost.
  for (unsigned i = 0; i < kPadMcqQueues; ++i) (void) padMcqDrainCq (gPadMcq.q[i], false);
  const uint32_t lost = __atomic_load_n (&gPadMcq.activeMask, __ATOMIC_ACQUIRE);
  r.lastLost = lost;
  r.lastUnsaved = gPadUnsaved.any ();
  bool good = false;
  if (!alone || !allowed) {
    ++r.refused;
  } else {
    r.lastPin = !r.lastUnsaved && reason != kPadResetAsked;
    good = gPadReset.run (r.lastPin, &r.lastTries);
    r.lastStep = gPadReset.failed;
    r.lastCode = gPadReset.code;
  }
  if (good) {
    ++r.good;
  } else {
    // The controller must not write to memory that its commands no longer own.
    gPadResetPort.quiet ();
    hostWrite (0x24, 0);
    hostWrite (0x34, 0);
    ++r.failed;
    gHost.poisoned = true;
    gHost.ready = false;
    recordTransport (kIOReturnTimeout, 0x0fU);
    __atomic_store_n (&gPadMcq.activeMask, 0U, __ATOMIC_RELEASE);
  }
  for (unsigned s = 0; s < gSlotCount; ++s) {
    if (!(lost & (1U << s))) continue;
    __atomic_and_fetch (&gOutstanding, ~gSlotGeom[s].bit, __ATOMIC_RELEASE);
    __atomic_store_n (&gSlotIssuedAt[s], 0, __ATOMIC_RELAXED);
    PadAsyncReq &req = gPadAsyncReqs[s];
    if (__atomic_load_n (&req.state, __ATOMIC_ACQUIRE) == 1U) {
      req.lost = good ? 1 : 2;
      (void) padUfsAsyncIrqClaimMcq (s);
      ++r.resentAsync;
    } else {
      __atomic_or_fetch (&gPadLostMask, 1U << s, __ATOMIC_RELEASE);
      __atomic_add_fetch (&gSlotGen[s], 1, __ATOMIC_RELEASE);
      ++r.resentSync;
    }
  }
  if (r.lastPin) __atomic_store_n (&gPadWbRestore, true, __ATOMIC_RELEASE);
  absolutetime_to_nanoseconds (mach_absolute_time () - started, &ns);
  r.lastMs = static_cast<uint32_t> (ns / 1000000ULL);
  padUfsResetOpen ();
  for (unsigned s = 0; s < gSlotCount; ++s) if (lost & (1U << s)) thread_wakeup ((event_t) (uintptr_t) &gSlotGen[s]);
  padUfsAsyncIrqFlushWake ();
  IOLog ("OPD2404 UFS reset (%s): %s at \"%s\", tries=%u device=%u unsaved=%u lost=%08x %u ms is=%08x hcs=%08x uic=%x/%x/%x/%x/%x\n",
         kPadResetReasons[reason], good ? "done" : "FAILED, storage stopped", PadUfsReset::kStepNames[r.lastStep], r.lastTries,
         r.lastPin ? 1U : 0U, r.lastUnsaved ? 1U : 0U, lost, r.lastMs, r.status, r.host, r.uic[0], r.uic[1], r.uic[2], r.uic[3], r.uic[4]);
}

static void padUfsResetThread (void *, wait_result_t)
{
  gPadResetThread = current_thread ();
  PadUfsResetPort &p = gPadResetPort;
  p.phyBase = mapPhys (0x01d80000ULL, 0x2000, p.phyMap);
  p.gccBase = mapPhys (GCC_BASE + 0x77000ULL, 0x1000, p.gccMap);
  p.pinBase = mapPhys (0x0f1df000ULL, 0x1000, p.pinMap);
  if (p.phyBase && p.gccBase && p.pinBase && gHost.lock) {
    IOLockLock (gHost.lock);    // one UIC command at a time, like native_ufs_dme_get
    (void) gPadReset.take ();
    IOLockUnlock (gHost.lock);
    __atomic_store_n (&gPadRecover.started, true, __ATOMIC_RELEASE);
  }
  for (;;) {
    const uint32_t reason = __atomic_load_n (&gPadRecover.reason, __ATOMIC_ACQUIRE), wanted = __atomic_load_n (&gPadRecover.wanted, __ATOMIC_ACQUIRE);
    if (reason && wanted == gPadRecover.generation + 1U) {
      __atomic_store_n (&gPadRecover.wanted, 0U, __ATOMIC_RELEASE);
      padUfsResetRun (reason);
      continue;
    }
    if (reason && wanted) {     // asked for by somebody who had not seen the last one yet
      __atomic_store_n (&gPadRecover.wanted, 0U, __ATOMIC_RELEASE);
      __atomic_store_n (&gPadRecover.reason, 0U, __ATOMIC_RELEASE);
    }
    padUfsRecoverSleep (&gPadRecover.wanted, 100000);
  }
}

static void padUfsRecoverInit (void)
{
  static bool once = false;
  if (once) return;
  once = true;
  thread_t th = nullptr;
  if (kernel_thread_start (padUfsResetThread, nullptr, &th) == KERN_SUCCESS) thread_deallocate (th);
}

// 0 and 1: off and on. 2: reset now, the device stays alone. 3: write everything out, then reset now with the device.
extern "C" int opd2404_ufs_reset_trigger (int mode)
{
  if (mode == 0 || mode == 1) { gPadRecover.off = mode == 0; return 0; }
  if (mode != 2 && mode != 3) return EINVAL;
  if (mode == 3) (void) hostSyncCache ();
  const uint32_t refused = gPadRecover.refused, generation = __atomic_load_n (&gPadRecover.generation, __ATOMIC_ACQUIRE);
  if (!padUfsRecoverRequest (mode == 3 ? kPadResetAskedPin : kPadResetAsked, generation)) return ENOTSUP;
  for (unsigned tries = 0; tries < 6000U && __atomic_load_n (&gPadRecover.generation, __ATOMIC_ACQUIRE) == generation; ++tries)
    padUfsRecoverSleep (&gPadRecover.generation, 10000);
  return gHost.poisoned || gPadRecover.generation == generation ? EIO : gPadRecover.refused != refused ? EAGAIN : 0;
}
extern "C" int opd2404_ufs_reset_enabled (void) { return gPadRecover.off ? 0 : 1; }

extern "C" unsigned opd2404_ufs_reset_report (char *out, size_t size)
{
  if (!out || !size) return 0;
  const PadUfsRecoverState &r = gPadRecover;
  const PadUfsReset::Snapshot &s = gPadReset.snap;
  const int n = snprintf (out, size,
                          "OPD2404 UFS reset: on=%u ready=%u good=%u failed=%u refused=%u resent=%u/%u unsaved=%u cache_lost=%u\n"
                          "  last: %s at \"%s\" code=%x tries=%u device=%u unsaved=%u lost=%08x %u ms is=%08x hcs=%08x uic=%x/%x/%x/%x/%x\n"
                          "  link: complete=%u missing=%u G%u/%u L%u/%u rate=%u power=%x mhz=%u cfg=%08x/%08x/%08x/%08x ahit=%08x hce=%x ver=%08x pin=%x\n"
                          "  attributes: d002=%x 9007=%x a00b=%x 9004=%x (%x) 15a8=%x 15a7=%x device %x/%x (%x) phy_other=%u first=%08x",
                          r.off ? 0U : 1U, padUfsRecoverReady () ? 1U : 0U, r.good, r.failed, r.refused, r.resentSync, r.resentAsync, gPadUnsaved.any () ? 1U : 0U, gPadUnsaved.lost ? 1U : 0U,
                          kPadResetReasons[r.lastReason], PadUfsReset::kStepNames[r.lastStep], r.lastCode, r.lastTries, r.lastPin ? 1U : 0U, r.lastUnsaved ? 1U : 0U,
                          r.lastLost, r.lastMs, r.status, r.host, r.uic[0], r.uic[1], r.uic[2], r.uic[3], r.uic[4],
                          s.complete ? 1U : 0U, s.missing, s.speed[0], s.speed[1], s.speed[2], s.speed[3], s.speed[4], s.power, s.coreMhz, s.cfg0, s.cfg1, s.cfg2, s.ah8Cfg,
                          s.ahit, s.control, s.version, gPadResetPort.pinBase ? read32 (gPadResetPort.pinBase, 0) : 0xffffffffU,
                          s.before[0], s.before[1], s.before[2], s.before[3], s.beforeHave, s.after[0], s.after[1], s.after[2], s.after[3], s.afterHave,
                          s.phyOther, s.phyFirst);
  return n > 0 ? static_cast<unsigned> (n < static_cast<int> (size) ? n : static_cast<int> (size - 1)) : 0;
}
