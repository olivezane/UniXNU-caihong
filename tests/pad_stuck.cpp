// c++ -std=c++20 -fsanitize=address,undefined -I firmware/Platforms/OnePlus/caihongPkg/Drivers/PadProbeResetDxe tests/pad_stuck.cpp
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#define STATIC static
#define CONST const
using UINT64 = uint64_t; using UINTN = uintptr_t;
#include "PadStuck.h"
static UINT64 at(UINT64 *p) { return reinterpret_cast<uintptr_t>(p); }
int main() {
  constexpr size_t N = 2048;
  auto *stack = static_cast<UINT64 *>(aligned_alloc(16, N * 8));
  UINT64 *end = stack + N, pc[14];
  for (size_t i = 0; i < N; ++i) stack[i] = 0x1111 * i;
  assert(!PadStuckContext(stack, end) && PadStuckCallers(stack, end, pc, 14) == 0);          // nothing saved
  auto save = [&](size_t word, UINT64 elr, UINT64 lr, UINT64 fp) {
    stack[word + PAD_CONTEXT_FP] = fp; stack[word + PAD_CONTEXT_LR] = lr;
    stack[word + PAD_CONTEXT_SP] = at(stack + word + PAD_CONTEXT_WORDS); stack[word + PAD_CONTEXT_ELR] = elr;
  };
  // The outer interrupt hit module code with two callers; the inner one hit a timer callback on the same stack.
  stack[1000] = at(stack + 1100); stack[1001] = 0xa2; stack[1100] = 0; stack[1101] = 0xa3;
  save(800, 0xa0, 0xa1, at(stack + 1000));
  assert(PadStuckContext(stack + 1, end) == stack + 800);
  assert(PadStuckCallers(stack, end, pc, 14) == 4 && pc[0] == 0xa0 && pc[1] == 0xa1 && pc[2] == 0xa2 && pc[3] == 0xa3);
  stack[500] = at(stack + 780); stack[501] = 0xb1; stack[780] = at(stack + 1000); stack[781] = 0xc0;  // 0xc0: the exception entry
  save(300, 0xb0, 0xb1, at(stack + 500));
  assert(PadStuckCallers(stack, end, pc, 14) == 5 && pc[0] == 0xb0 && pc[1] == 0xb1 && pc[2] == 0xc0 && pc[3] == 0xa2 && pc[4] == 0xa3);
  assert(PadStuckCallers(stack, end, pc, 3) == 3 && PadStuckCallers(stack, end, pc, 1) == 0);
  // Damaged chains end instead of running away: backwards, odd, outside, in the last word.
  for (UINT64 bad : {at(stack + 400), at(stack + 500), at(stack + 600) + 4, at(end), at(end - 1), UINT64(0), ~UINT64(0)}) {
    stack[500] = bad;
    assert(PadStuckCallers(stack, end, pc, 14) == 2);
  }
  assert(PadStuckContext(end - 100, end) == nullptr);                                          // a block that does not fit
  // The layout is that of ExceptionSupport.S.
  assert(PAD_CONTEXT_WORDS * 8 == 0x330 && PAD_CONTEXT_FP * 8 == 0xe8 && PAD_CONTEXT_LR * 8 == 0xf0 && PAD_CONTEXT_SP * 8 == 0xf8 && PAD_CONTEXT_ELR * 8 == 0x300);
  free(stack); puts("pad_stuck: ok");
}
