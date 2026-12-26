// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// Interlaced H.264 is recognised before a session starts. From GuangYiDing/OPPO-Pad-Mini-macOS-Release at 55fb074 (tests/video_host_test.cpp).
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package/iris33 -I sources/UniXNU-sheng/drivers/QcomIris/kernel
//   tests/pad_video_interlace.cpp -o /tmp/t && /tmp/t
#include "VtInterlace.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>

// The avcC tells whether an H.264 stream may be interlaced. The parameter sets were written by x264 and FFmpeg; the expected
// values are the encoder's settings, and what FFmpeg's trace_headers filter reads as frame_mbs_only_flag.
static void testAvcInterlaced() {
    using namespace vtwire;
    struct { const char *sps; bool interlaced; } cases[] = {
        {"6764002aacd940780227e59a808080a0000003002000000f01e30632c0", false},      // High 1080p60
        {"6742c02ad900780227e59a808080a0000003002000000f01e30649", false},          // Constrained Baseline 1080p60
        {"67641034acb80f0044fcb350101014000003000400000300f010", false},            // High Intra 1080p30
        {"6764000cacd9452e9a808080a0000003002000000781e28532c0", false},            // 80x80
        {"67640029ac720440d83de6e6a0202028000003000800000301e078c18c23", false},    // 854x480, 16 reference frames
        {"67640029acd94078044fdcd4040405000003000100000300321f162d96", true},       // 1080i50, MBAFF
        {"67640029acd940780447dcd4040405000003000100000300320f183196", true},       // progressive pictures in an interlaced stream
        // Written bit by bit from 7.3.2.1.1, for the parts neither encoder uses: 4:4:4 with separate planes, scaling lists and
        // picture order count type 1; 4:2:2 with a scaling matrix without lists.
        {"677ac00a0e1263280e701ed821c2242308a11610013e07ec21042458000003000800000300050880640083a38980", false},
        {"6764101fb4b003458b078d80", false},
        // delta_scale far outside its range (7.4.2.1.1.1: -128 to 127): no signed overflow.
        {"67640028ad8000000300fffffffefffe03c078022640", false},
    };
    std::vector<std::vector<uint8_t>> sets;
    for (const auto &c : cases) {
        std::vector<uint8_t> sps;
        for (const char *h = c.sps; *h; h += 2) {
            unsigned v = 0;
            assert(std::sscanf(h, "%2x", &v) == 1);
            sps.push_back(uint8_t(v));
        }
        bool known = false;
        assert(avcFrameMbsOnly(sps.data(), uint32_t(sps.size()), known) == !c.interlaced && known);
        std::vector<uint8_t> avcC = {1, sps[1], sps[2], sps[3], 0xff, 0xe1, uint8_t(sps.size() >> 8), uint8_t(sps.size())};
        avcC.insert(avcC.end(), sps.begin(), sps.end());
        assert(avcInterlaced(avcC.data(), uint32_t(avcC.size())) == c.interlaced);
        sets.push_back(sps);
        // Cut off anywhere: no read outside, and never taken for interlaced.
        for (size_t n = 0; n < avcC.size(); ++n) {
            const std::vector<uint8_t> part(avcC.begin(), avcC.begin() + long(n));
            assert(!avcInterlaced(part.data(), uint32_t(n)));
        }
    }
    const std::vector<uint8_t> zeros(64, 0);
    assert(!avcInterlaced(zeros.data(), uint32_t(zeros.size())));
    std::vector<uint8_t> bad = {0x67, 100, 0, 40};
    bad.resize(40, 0);
    bool known = true;
    avcFrameMbsOnly(bad.data(), uint32_t(bad.size()), known);
    assert(!known);
    // Records with several sets: each of them counts, and one that is complete but cannot be read does not.
    const auto record = [](std::initializer_list<std::vector<uint8_t>> all) {
        std::vector<uint8_t> avcC = {1, 100, 0, 40, 0xff, uint8_t(0xe0 | all.size())};
        for (const auto &sps : all) {
            avcC.push_back(uint8_t(sps.size() >> 8));
            avcC.push_back(uint8_t(sps.size()));
            avcC.insert(avcC.end(), sps.begin(), sps.end());
        }
        return avcInterlaced(avcC.data(), uint32_t(avcC.size()));
    };
    assert(!record({sets[0], sets[3]}) && record({sets[0], sets[5]}) && record({sets[5], sets[0]}));
    assert(!record({bad}) && !record({bad, sets[0]}) && record({bad, sets[5]}));
}

int main() {
    testAvcInterlaced();
    std::puts("pad_video_interlace: ok");
}
