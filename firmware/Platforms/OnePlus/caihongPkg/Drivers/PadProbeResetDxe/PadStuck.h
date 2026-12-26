/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Where the firmware is when a start takes too long. A timer event runs on the stack of the code it interrupted, and the exception entry
 * (CpuExceptionHandlerLib, ExceptionSupport.S) has put all registers there. Test: tests/pad_stuck.cpp.
 */
#ifndef PAD_STUCK_H
#define PAD_STUCK_H

// Words of the saved registers: x29, x30, the stack pointer before the interrupt, and the address where the code goes on.
#define PAD_CONTEXT_WORDS  102
#define PAD_CONTEXT_FP     29
#define PAD_CONTEXT_LR     30
#define PAD_CONTEXT_SP     31
#define PAD_CONTEXT_ELR    96

// The saved stack pointer always names the end of the block it is in; nothing else on the stack does. The first one is the latest interrupt.
STATIC CONST UINT64 *
PadStuckContext (CONST UINT64 *Low, CONST UINT64 *High)
{
  CONST UINT64 *Word = (CONST UINT64 *)(((UINTN)Low + 15) & ~(UINTN)15);
  for (; (UINTN)Word + PAD_CONTEXT_WORDS * 8 <= (UINTN)High; Word += 2) {
    if (Word[PAD_CONTEXT_SP] == (UINT64)(UINTN)(Word + PAD_CONTEXT_WORDS)) {
      return Word;
    }
  }
  return NULL;
}

// Fills Pc with the interrupted address and its callers; returns how many.
STATIC UINTN
PadStuckCallers (CONST UINT64 *Low, CONST UINT64 *High, UINT64 *Pc, UINTN Max)
{
  CONST UINT64 *Context = PadStuckContext (Low, High);
  UINTN Count = 0;
  if (Context == NULL || Max < 2) {
    return 0;
  }
  Pc[Count++] = Context[PAD_CONTEXT_ELR];
  Pc[Count++] = Context[PAD_CONTEXT_LR];
  UINT64 Frame = Context[PAD_CONTEXT_FP];
  UINT64 Above = (UINT64)(UINTN)Context;
  while (Count < Max && Frame > Above && (Frame & 7) == 0 && Frame <= (UINT64)(UINTN)High - 16) {
    CONST UINT64 *Record = (CONST UINT64 *)(UINTN)Frame;
    // A function that already has its own frame repeats the link register here.
    if (Record[1] != Pc[Count - 1]) {
      Pc[Count++] = Record[1];
    }
    Above = Frame;
    Frame = Record[0];
  }
  return Count;
}

#endif
