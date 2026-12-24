// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "PadDpuRm.h"
#include <initializer_list>

using pad_dpu::Geometry;
using pad_dpu::Video;
using namespace pad_dpu::rm;

int main() {
    // 1. Verify encodeStage against sde_hw_ctl.c:228-240 (including stage >= 8 sec_bit_mask).
    {
        uint32_t e[5]{};
        e[0] = 1u << 24;
        encodeStage(0, 0, 5, e); // VIG0 REC0 @ 5
        encodeStage(1, 0, 5, e); // VIG1 REC0 @ 5
        encodeStage(4, 0, 6, e); // DMA0 REC0 @ 6
        assert(e[0] == 0x0118002du && e[1] == 0u && e[2] == 0u && e[3] == 0u && e[4] == 0u);
    }
    {
        uint32_t e[5]{};
        encodeStage(0, 0, 8, e);  // VIG0 @ 8 -> low 3 bits = 0, EXT1 BIT(0)
        encodeStage(3, 0, 9, e);  // VIG3 @ 9 -> low 3 bits = 1<<26, EXT1 BIT(6)
        encodeStage(4, 0, 10, e); // DMA0 @ 10 -> low 3 bits = 2<<18, EXT1 BIT(16)
        encodeStage(8, 0, 7, e);  // DMA4 REC0 @ 7 -> EXT4[3:0]
        encodeStage(9, 1, 11, e); // DMA5 REC1 @ 11 -> EXT4[15:12]
        encodeStage(5, 1, 12, e); // DMA1 REC1 @ 12 -> EXT2[15:12]
        encodeStage(2, 1, 6, e);  // VIG2 REC1 @ 6 -> EXT3[11:8]
        assert(e[0] == ((1u << 26) | (2u << 18)));
        assert(e[1] == ((1u << 0) | (1u << 6) | (1u << 16)));
        assert(e[2] == (12u << 12));
        assert(e[3] == (6u << 8));
        assert(e[4] == (7u | (11u << 12)));
    }

    // 2. Verify border & dim color packing (GBR+A).
    {
        uint32_t c0 = 1, c1 = 1, a = 0;
        packBorderColor(0xff000000u, c0, c1);
        assert(c0 == 0u && c1 == 0u);
        packBorderColor(0xff112233u, c0, c1);
        assert(c0 == (0x222u | (0x333u << 16)) && c1 == (0x111u | (0xfffu << 16)));
        packDimColor(0x80ff0080u, c0, c1, a);
        assert(a == 0x80u && c0 == (0x000u | (0x808u << 16)) && c1 == (0xfffu | (0x800u << 16)));
    }

    // 3. Fullscreen layer 0 -> VIG0..3 local, no borrow, no MR.
    {
        bool act[4] = {true};
        Geometry g[4] = {{0, 0, 3000, 2120, 0, 0, 3000, 2120}};
        Video v[4]{};
        LayerCaps caps[4] = {{true}};
        Plan p{};
        assert(allocate(act, g, v, caps, true, true, p));
        assert(p.count == 4 && !p.borrowed && !p.usesDma45 && !p.usesMr && p.pipeMask == 0xfu);
    }

    // 4. 3 overlapping unscaled layers in slice 0 only -> VIG0, DMA0, borrow DMA1 (no DMA4/5).
    {
        bool act[4] = {true, true, true, false};
        Geometry g[4] = {
            {0, 0, 500, 500, 0, 0, 500, 500},
            {0, 0, 400, 400, 50, 50, 400, 400},
            {0, 0, 300, 300, 100, 100, 300, 300},
        };
        Video v[4]{};
        LayerCaps caps[4] = {{true}, {true}, {true}};
        Plan p{};
        assert(allocate(act, g, v, caps, true, true, p));
        assert(p.count == 3 && p.borrowed && !p.usesDma45 && !p.usesMr);
    }

    // 5. Fullscreen base + 4x fullscreen overlay = 8 pipes + 2 overlapping badges in slice 0 -> borrows DMA4/5!
    {
        bool act[4] = {true, true, true, true};
        Geometry g[4] = {
            {0, 0, 3000, 2120, 0, 0, 3000, 2120},
            {0, 0, 3000, 2120, 0, 0, 3000, 2120},
            {0, 0, 200, 200, 10, 10, 200, 200},
            {0, 0, 200, 200, 20, 20, 200, 200},
        };
        Video v[4]{};
        LayerCaps caps[4] = {{true}, {true}, {true}, {true}};
        Plan p{};
        assert(allocate(act, g, v, caps, true, true, p));
        assert(p.count == 10 && p.usesDma45 && !p.usesMr);
        // When DP owns DMA4/5, overlapping slice-0 4-layer stack cannot use DMA4/5 or MR -> returns false!
        Plan pNoDp{};
        assert(!allocate(act, g, v, caps, false, true, pNoDp));
    }

    // 6. SmartDMA v2.5 TIME_MX & PARALLEL when all 8 pipes busy (DP owns DMA4/5).
    {
        bool act[4] = {true, true, true, true};
        Geometry g[4] = {
            {0, 0, 3000, 2120, 0, 0, 3000, 2120},
            {0, 0, 3000, 2120, 0, 0, 3000, 2120},
            {0, 0, 100, 100, 0, 0, 100, 100},     // slice 0, y=0..100
            {0, 0, 100, 100, 0, 200, 100, 100},   // slice 0, y=200..300 (gap >= 2 vs layer 2)
        };
        // Wait: layers 0 and 1 span y=0..2120 across all 4 slices; make layer 2 only overlap 0/1:
        // Replace layer 1 with top banner (y=0..100) so layer 3 at y=200..300 shares TIME_MX with layer 1!
        g[1] = {0, 0, 3000, 100, 0, 0, 3000, 100};
        Video v[4]{};
        LayerCaps caps[4] = {{true}, {true}, {true}, {true}};
        Plan p{};
        // Full 4-slice layer 0 (4) + 4-slice layer 1 (4) + slice-0 layer 2 (1) -> layer 2 fails against y=0..100;
        // Put layer 2 at y=500..600 (TIME_MX with layer 1 on slice 0) and layer 3 at x=800, y=500..600 (slice 1)!
        g[2] = {0, 0, 100, 100, 10, 500, 100, 100};
        g[3] = {0, 0, 100, 100, 800, 500, 100, 100};
        assert(allocate(act, g, v, caps, false, true, p));
        assert(p.count == 10 && !p.usesDma45 && p.usesMr);
    }

    // 7. 26C5035r underlay ordering: video in slot 2 goes below UI in slot 1.
    {
        bool act[4] = {false, true, true, false};
        Geometry g[4] = {{}, {0, 0, 64, 64, 100, 100, 64, 64}, {0, 0, 1920, 1080, 0, 0, 1920, 1080}, {}};
        Video v[4]{};
        v[2].uvPitch = 1920; v[2].matrix = 709;
        LayerCaps caps[4] = {{}, {true}, {false}, {}};
        Plan p{};
        assert(allocate(act, g, v, caps, true, true, p));
        bool sawVid = false, sawUi = false;
        for (unsigned i = 0; i < p.count; ++i) {
            if (p.items[i].layer == 2) { assert(p.items[i].stage == 5 && isVig(p.items[i].pipe)); sawVid = true; }
            if (p.items[i].layer == 1) { assert(p.items[i].stage == 6); sawUi = true; }
        }
        assert(sawVid && sawUi);
    }

    // 8. The page Safari showed on the tablet: desktop, pointer and a 640x360 movie, in the page and on the whole screen.
    {
        bool act[4] = {true, true, true, false};
        Geometry g[4] = {{0, 0, 3000, 2120, 0, 0, 3000, 2120}, {0, 0, 128, 128, 1490, 1050, 128, 128},
                         {0, 0, 640, 360, 112, 606, 1724, 970}, {}};
        Video v[4]{};
        v[2].uvPitch = 832; v[2].matrix = 601;
        LayerCaps caps[4] = {{true}, {true}, {false}, {}};
        for (const bool dma45 : {true, false}) {
            Plan p{};
            act[1] = dma45;   // an external display takes DMA4 and DMA5; then there is no pipe left for the pointer over a wide movie
            g[2] = {0, 0, 640, 360, 112, 606, 1724, 970};
            assert(allocate(act, g, v, caps, dma45, true, p));
            g[2] = {0, 0, 640, 360, 0, 216, 3000, 1688};
            assert(allocate(act, g, v, caps, dma45, true, p));
            g[2] = {0, 0, 370, 208, 0, 216, 3000, 1688};   // more than 8 times
            assert(!allocate(act, g, v, caps, dma45, true, p));
        }
        act[1] = true;
        caps[0] = {false};   // the desktop is compressed: each of its pipes serves one rectangle
        Plan p{};
        g[2] = {0, 0, 640, 360, 112, 606, 1724, 970};
        assert(allocate(act, g, v, caps, true, true, p));
        g[2] = {0, 0, 640, 360, 0, 216, 3000, 1688};
        assert(allocate(act, g, v, caps, true, true, p));
    }

    // A desktop size other than the panel's (1600x1130, image 104): the scaled desktop takes all four VIGs, so a scaled pointer finds no pipe
    // and the picture stood still. Shown at its own size it goes to the DMA pipes, wherever it is.
    {
        bool act[4] = {true, true, false, false};
        Geometry g[4]{};
        g[0] = {0, 0, 1600, 1130, 0, 0, 3000, 2120};
        Video v[4]{};
        LayerCaps caps[4] = {};
        Plan p{};
        const Geometry at[] = {{0, 0, 64, 64, 700, 900, 120, 120}, {0, 0, 64, 64, 1440, 0, 120, 120}, {0, 0, 10, 12, 2981, 2097, 19, 23},
                               {0, 0, 320, 320, 2700, 1820, 300, 300}, {5, 7, 59, 57, 0, 0, 111, 107}};
        for (const auto &c : at) {
            g[1] = c;
            assert(!allocate(act, g, v, caps, true, true, p));
            assert(unscalePointer(g[1]) && !g[1].scaled() && g[1].sx == c.sx && g[1].sy == c.sy && g[1].dx == c.dx && g[1].dy == c.dy);
            assert(g[1].sw && g[1].sh && g[1].sw <= c.sw && g[1].sh <= c.sh && g[1].dx + g[1].dw <= 3000u && g[1].dy + g[1].dh <= 2120u);
            assert(allocate(act, g, v, caps, true, true, p));
            for (unsigned i = 0; i < p.count; ++i) assert(isVig(p.items[i].pipe) == (p.items[i].layer == 0));
        }
        Geometry same = {0, 0, 64, 64, 10, 10, 64, 64}, window = {0, 0, 1000, 700, 10, 10, 1875, 1312};
        assert(!unscalePointer(same) && !unscalePointer(window) && window.dw == 1875u);
    }

    std::puts("pad_dpu_rm: OK");
    return 0;
}
