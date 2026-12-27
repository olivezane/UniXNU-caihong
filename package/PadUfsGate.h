// SPDX-License-Identifier: BSD-2-Clause-Patent
// Keeps every user of the UFS controller's registers out while PadUfsRecover.inc resets it. Included before RootCommands.h.
#pragma once
#include "PadUfsReset.h"

// Everybody counts himself in at his own cache line (a command at its slot's), then looks whether the gate is closed. The reset closes the
// gate, then waits for the counters: one of the two always sees the other.
static constexpr unsigned kPadGateShared = kSlots, kPadGateIrq = kSlots + 1;
struct alignas (64) PadUfsGateUse { volatile uint32_t count; };
static PadUfsGateUse gPadGateUse[kSlots + 2];
static volatile bool gPadGateClosed = false, gPadGateIrqOff = false;
static thread_t gPadResetThread = nullptr;
static volatile uint32_t gPadLostMask = 0;   // slots whose command the controller forgot in a reset and whose sender still waits
static PadUfsReset::Unsaved gPadUnsaved;
static uint64_t gPadFlushMark[kSlots] = {};

extern "C" bool padUfsWriteRefused (uint8_t opcode);   // PadUfsMcq.inc
extern "C" bool padUfsFlushed (unsigned slot);
extern "C" bool padUfsIssueWait (unsigned slot);
extern "C" int padUfsRecover (unsigned slot);   // 0 give up, 1 look again, 2 send again, -1 a command of the reset itself

static bool padUfsResetOwner (void)
{
  return __atomic_load_n (&gPadGateClosed, __ATOMIC_RELAXED) && current_thread () == gPadResetThread;
}
static bool padUfsGateEnter (unsigned index, const volatile bool *closed)
{
  __atomic_add_fetch (&gPadGateUse[index].count, 1, __ATOMIC_SEQ_CST);
  if (!__atomic_load_n (closed, __ATOMIC_SEQ_CST)) return true;
  __atomic_sub_fetch (&gPadGateUse[index].count, 1, __ATOMIC_SEQ_CST);
  return false;
}
static void padUfsGateLeave (unsigned index) { __atomic_sub_fetch (&gPadGateUse[index].count, 1, __ATOMIC_SEQ_CST); }

// For a look at the registers: not open during a reset, and does not wait.
struct PadUfsRegsGate {
  const unsigned index;
  const bool owner, held, open;
  explicit PadUfsRegsGate (unsigned i) : index (i), owner (padUfsResetOwner ()), held (!owner && padUfsGateEnter (i, &gPadGateClosed)), open (owner || held) {}
  ~PadUfsRegsGate () { if (held) padUfsGateLeave (index); }
};
struct PadUfsIrqGate {
  const bool open;
  PadUfsIrqGate () : open (padUfsGateEnter (kPadGateIrq, &gPadGateIrqOff)) {}
  ~PadUfsIrqGate () { if (open) padUfsGateLeave (kPadGateIrq); }
};
// For a command: waits for the end of a reset.
struct PadUfsIssueGate {
  const unsigned slot;
  const bool owner;
  bool open;
  explicit PadUfsIssueGate (unsigned s) : slot (s), owner (padUfsResetOwner ()), open (owner || padUfsGateEnter (s, &gPadGateClosed) || padUfsIssueWait (s)) {}
  // The controller reports an error: true when a reset has cured it.
  bool recover ()
  {
    if (owner || !open) return false;
    padUfsGateLeave (slot);
    const int result = padUfsRecover (slot);
    open = padUfsGateEnter (slot, &gPadGateClosed) || padUfsIssueWait (slot);
    return open && result > 0;
  }
  ~PadUfsIssueGate () { if (open && !owner) padUfsGateLeave (slot); }
};
