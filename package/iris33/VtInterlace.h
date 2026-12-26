// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// Whether an H.264 stream may hold interlaced pictures, from its avcC. IrisSession.c takes progressive streams only and finds out after the
// session has started: the player then waits for ever. msm_video.ko of the stock firmware decodes them only into its compressed picture
// format ("interlace with non-ubwc color format is unsupported"), and the pictures here are linear.
// From GuangYiDing/OPPO-Pad-Mini-macOS-Release at 55fb074 (board/opd2515/package/qcom_iris/kernel/VtWire.h), unchanged.
#pragma once
#include <stdint.h>
#include "VtWire.h"

namespace vtwire {

// Reads the bits of an H.264 NAL unit without its emulation prevention bytes (00 00 03; H.264 7.3.1, 7.2).
class NalBits {
public:
    NalBits(const uint8_t *bytes, uint32_t count) : p(bytes), n(count) {}
    uint32_t bit() {
        if (!left) {
            if (at < n && zeros >= 2 && p[at] == 3) { ++at; zeros = 0; }
            if (at >= n) { good = false; return 0; }
            byte = p[at++];
            zeros = byte ? 0 : zeros + 1;
            left = 8;
        }
        return byte >> --left & 1u;
    }
    uint32_t bits(unsigned count) { uint32_t v = 0; while (count--) v = v << 1 | bit(); return v; }
    uint32_t ue() {   // Exp-Golomb, 9.1
        unsigned zeroBits = 0;
        while (good && !bit()) if (++zeroBits > 31) good = false;
        return good ? (1u << zeroBits) - 1 + bits(zeroBits) : 0;
    }
    bool ok() const { return good; }
private:
    const uint8_t *p;
    uint32_t n, at = 0;
    unsigned left = 0, zeros = 0;
    uint8_t byte = 0;
    bool good = true;
};

// Whether an H.264 sequence parameter set (the NAL unit, its header byte included) says that every picture is a whole frame
// (frame_mbs_only_flag, 7.3.2.1.1): false for one that allows fields or MBAFF, `known` false for one that cannot be read.
inline bool avcFrameMbsOnly(const uint8_t *sps, uint32_t size, bool &known) {
    known = false;
    if (size < 5 || (sps[0] & 0x1f) != 7) return false;
    const uint8_t profile = sps[1];
    NalBits b(sps + 4, size - 4);
    b.ue();   // seq_parameter_set_id
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 || profile == 83 || profile == 86 ||
        profile == 118 || profile == 128 || profile == 138 || profile == 139 || profile == 134 || profile == 135) {
        const uint32_t chroma = b.ue();
        if (chroma == 3) b.bit();   // separate_colour_plane_flag
        b.ue(); b.ue(); b.bit();    // bit depths, qpprime_y_zero_transform_bypass_flag
        if (b.bit())                // seq_scaling_matrix_present_flag
            for (unsigned i = 0; i < (chroma != 3 ? 8u : 12u) && b.ok(); ++i) {
                if (!b.bit()) continue;
                int32_t last = 8, next = 8;
                for (unsigned j = 0; j < (i < 6 ? 16u : 64u) && b.ok(); ++j) {
                    if (next) {
                        const uint32_t k = b.ue();   // delta_scale, se(v)
                        next = int32_t((uint32_t(last) + ((k & 1) ? k / 2 + 1 : 0u - k / 2)) & 0xff);
                    }
                    if (next) last = next;
                }
            }
    }
    b.ue();   // log2_max_frame_num_minus4
    const uint32_t order = b.ue();
    if (order == 0) b.ue();
    else if (order == 1) {
        b.bit(); b.ue(); b.ue();   // delta_pic_order_always_zero_flag, offsets (their signs do not matter here)
        const uint32_t cycle = b.ue();
        if (cycle > 255) return false;
        for (uint32_t i = 0; i < cycle; ++i) b.ue();
    }
    b.ue(); b.bit(); b.ue(); b.ue();   // max_num_ref_frames, gaps, width and height in macroblocks
    const bool only = b.bit();
    known = b.ok();
    return only;
}

// Whether an avcC's parameter sets allow interlaced pictures. No for a record that cannot be read: it is treated as before.
inline bool avcInterlaced(const uint8_t *record, uint32_t size) {
    if (size < 7) return false;
    const uint8_t *p = record + 6, *end = record + size;
    for (unsigned i = 0, count = record[5] & 0x1f; i < count && end - p >= 2; ++i) {
        const uint32_t n = be16(p);
        if (uint32_t(end - p) - 2 < n) break;
        bool known = false;
        if (!avcFrameMbsOnly(p + 2, n, known) && known) return true;
        p += 2 + n;
    }
    return false;
}

}  // namespace vtwire
