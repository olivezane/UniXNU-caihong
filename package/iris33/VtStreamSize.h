// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, UniXNU contributors. All rights reserved.
#pragma once
#include <stdint.h>

namespace vtwire {

// The size of a decoder's pictures, which the guest's pixel buffers get. At its start a stream has the size its format description
// gives, whatever the coded one is rounded up to: the stream's own (`visible`) is taken only where it differs by a whole block of 16.
// After a change inside the stream (`change`) nobody but the stream knows. True where the size is a new one.
// From GuangYiDing/OPPO-Pad-Mini-macOS-Release at 55fb074 (VtWire.h).
inline bool takeStreamSize(uint32_t visibleWidth, uint32_t visibleHeight, bool change, uint32_t &width, uint32_t &height) {
    if (!visibleWidth || !visibleHeight || (visibleWidth == width && visibleHeight == height)) return false;
    if (!change && (visibleWidth + 15) / 16 == (width + 15) / 16 && (visibleHeight + 15) / 16 == (height + 15) / 16) return false;
    width = visibleWidth;
    height = visibleHeight;
    return true;
}

}  // namespace vtwire
