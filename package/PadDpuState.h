// SPDX-License-Identifier: BSD-2-Clause-Patent
// Whether the storage driver has put the display's address tables in place (PadDpuTables.inc).
#pragma once
#include <stdint.h>

extern "C" uint32_t native_ufs_dpu_map(unsigned slot, const uint64_t *pages, unsigned count) __attribute__((weak_import));
extern "C" volatile uint32_t native_ufs_dpu_state __attribute__((weak_import));

// 0x80000000 | bank when they are. The failure codes are 0xdead...., so bit 31 alone would take those for success.
inline bool padDpuStateReady(uint32_t state) { return (state & 0xffff0000u) == 0x80000000u; }
inline bool padDpuMapReady() { return &native_ufs_dpu_map && &native_ufs_dpu_state && padDpuStateReady(native_ufs_dpu_state); }
