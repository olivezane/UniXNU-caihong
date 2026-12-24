// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// OPD2404 uses four 750-pixel slices. Each mixer has one VIG (scaler
// and CSC) and one unscaled DMA. External CTL1 owns DMA4/5 independently.
namespace pad_dpu {
constexpr unsigned lanes = 4, slice = 750, maxLayers = 4;
struct Geometry {
    uint32_t sx, sy, sw, sh, dx, dy, dw, dh;
    constexpr bool operator==(const Geometry &o) const {
        return sx == o.sx && sy == o.sy && sw == o.sw && sh == o.sh &&
               dx == o.dx && dy == o.dy && dw == o.dw && dh == o.dh;
    }
    constexpr bool scaled() const { return sw != dw || sh != dh; }
};
struct Video {
    uint32_t yBase, uvBase, yPitch, uvPitch, bytes;
    uint16_t matrix;
    bool ten, full;
    uint8_t transfer = 0; // pad_dpu::Transfer
    constexpr bool enabled() const { return uvPitch != 0; }
};
struct Ubwc {
    bool active;
    uint32_t pixelOffset, pixelPitch, flagPitch, totalBytes;
};

// A route is a pure function of the active layers, geometry and formats.
// Reusing it also requires identical strides and CSC choices. Pixel, flag
// and chroma offsets are applied to fresh addresses on every flip.
struct FetchLayout {
    const bool *active;
    const uint32_t *stride;
    const Geometry *geom;
    const Ubwc *ubwc;
    const Video *video;
    const uint32_t *format = nullptr;
    const uint8_t *transfer = nullptr;

    bool matches(const FetchLayout &o) const {
        for (unsigned i=0;i<maxLayers;++i) {
            if (active[i]!=o.active[i]) return false;
            if (!active[i]) continue;
            if (stride[i]!=o.stride[i] || !(geom[i]==o.geom[i])) return false;
            if (format && o.format && format[i]!=o.format[i]) return false;
            if (transfer && o.transfer && transfer[i]!=o.transfer[i]) return false;
            const auto &u=ubwc[i], &v=o.ubwc[i];
            if (u.active!=v.active || (u.active &&
                (u.pixelPitch!=v.pixelPitch || u.flagPitch!=v.flagPitch))) return false;
            const auto &a=video[i], &b=o.video[i];
            if (a.enabled()!=b.enabled() || (a.enabled() && (a.yPitch!=b.yPitch ||
                a.uvPitch!=b.uvPitch || a.matrix!=b.matrix || a.ten!=b.ten || a.full!=b.full ||
                a.transfer!=b.transfer)))
                return false;
        }
        return true;
    }
};
struct Plane {
    uint64_t offset, row, width, height, element, size;
};
// The scaler goes up to 20. A movie's chroma is scaled twice as much as its luma, so 8 is 16 there: enough for 640x360 on the whole screen.
inline uint32_t maxUpscale(const Video &v) { return v.enabled() ? 8u : 4u; }
inline bool videoFormat(uint32_t f) {
    return f == 0x34323076u || f == 0x34323066u || f == 0x78343230u || f == 0x78663230u;
}
inline bool validateVideo(uint32_t f, const Geometry &g, const Plane (&plane)[2],
                          uint64_t bytes, unsigned matrix, Video &out) {
    if (!videoFormat(f) || !bytes || bytes > (64u<<20) || !g.sw || !g.sh ||
        ((g.sx | g.sy | g.sw | g.sh) & 1u) ||
        (matrix != 601 && matrix != 709 && matrix != 2020)) return false;
    const bool ten = f == 0x78343230u || f == 0x78663230u;
    uint64_t end = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const auto &p = plane[i];
        const uint64_t sample = (ten ? 2u : 1u) << i;
        const uint64_t w = (uint64_t(g.sx) + g.sw) >> i;
        const uint64_t h = (uint64_t(g.sy) + g.sh) >> i;
        if (p.element != sample || p.width < w || p.height < h || (p.row & 15u) ||
            (p.offset & 63u) || p.row > 65535u || w * sample > p.row ||
            p.offset < end || p.offset >= bytes || !p.size || p.size > bytes - p.offset ||
            (h - 1u) * p.row + w * sample > p.size) return false;
        end = p.offset + p.size;
    }
    out = {uint32_t(plane[0].offset), uint32_t(plane[1].offset), uint32_t(plane[0].row),
           uint32_t(plane[1].row), uint32_t(end), uint16_t(matrix), ten,
           f == 0x34323066u || f == 0x78663230u, 0u};
    return true;
}
// WindowServer resends a refused frame forever, so a movie that only needs its crop or its description adjusted must not be refused. 4:2:0 is
// fetched in pairs: widen an odd crop by the missing line, as far as the planes go. validateVideo() still checks every bound afterwards.
inline void fitVideo(uint32_t f, Geometry &g, Plane (&plane)[2], uint64_t bytes) {
    const bool ten = f == 0x78343230u || f == 0x78663230u;
    if (!g.sw || !g.sh || g.sx > 16384u || g.sy > 16384u || g.sw > 16384u || g.sh > 16384u) return;
    for (unsigned i = 0; i < 2; ++i) {
        auto &p = plane[i];
        p.element = (ten ? 2u : 1u) << i;   // given by the format; not every producer fills it in
        const uint64_t limit = !i && plane[1].offset > p.offset && plane[1].offset < bytes ? plane[1].offset : bytes;
        if (p.offset >= limit || p.row > 65535u || p.height > 16384u) continue;
        // The software decoder's surfaces have a border around the picture and count it twice: the size it gives reaches into the next
        // plane or past the end (this tablet, 640x360). Only the lines that are fetched have to fit, and those are checked.
        if (!p.size) p.size = p.row * p.height;
        if (p.size > limit - p.offset) p.size = limit - p.offset;
    }
    const auto pairs = [](uint32_t &start, uint32_t &size, uint64_t luma, uint64_t chroma) {
        const uint64_t limit = luma / 2 < chroma ? luma & ~1ull : chroma * 2;
        const uint32_t first = start & ~1u;
        uint64_t end = (uint64_t(start) + size + 1u) & ~1ull;
        if (end > limit && end - limit <= 2u) end = limit;
        if (end > first) { start = first; size = uint32_t(end - first); }
    };
    pairs(g.sx, g.sw, plane[0].width, plane[1].width);
    pairs(g.sy, g.sh, plane[0].height, plane[1].height);
}
struct Mixer {
    int vig, dma;
    uint32_t vigStage, dmaStage;
};
struct Route {
    Mixer pipe[lanes];
    uint32_t activeMask;
    bool usesDma;
};
inline bool route(const bool *active, const Geometry *geom, const Video *video, Route &out) {
    out = {};
    for (unsigned i=0; i<lanes; ++i) out.pipe[i] = {-1, -1, 5, 6};
    // On 26C5035r the cursor/UI stays in slot 1 when CoreAnimation
    // detaches an opaque movie to slot 2 and disables the desktop
    // surface. The slot number is not its mixer stage. Keep the original
    // slot identities for subsequent partial updates and fence tracking.
    const bool underlay = !active[0] && active[1] && active[2] && !video[1].enabled() &&
                          video[2].enabled();
    for (unsigned k=0; k<maxLayers; ++k) {
        unsigned l = underlay && (k == 1 || k == 2) ? 3 - k : k;
        if (!active[l]) continue;
        const auto &g=geom[l];
        if (!g.sw || !g.sh || g.sx > 16384 || g.sw > 16384-g.sx ||
            g.sy > 16384 || g.sh > 16384-g.sy || !g.dw || !g.dh ||
            g.dx >= lanes*slice || g.dw > lanes*slice-g.dx || g.dy >= 2120 || g.dh > 2120-g.dy ||
            g.dw > g.sw*4 || g.sw > g.dw*4 || g.dh > g.sh*4 || g.sh > g.dh*4) return false;
        out.activeMask |= 1u<<l;
        for (unsigned i=g.dx/slice; i<=(g.dx+g.dw-1)/slice; ++i) {
            Mixer &m=out.pipe[i];
            if (m.vig < 0) { m.vig = int(l); continue; }
            if (m.dma >= 0) return false;
            // This mixer configuration blends premultiplied BGRA above
            // the opaque background. A second CSC cannot share a VIG.
            if (video[l].enabled()) return false;
            if (g.scaled()) {
                if (geom[m.vig].scaled() || video[m.vig].enabled()) return false;
                m.dma = m.vig; m.dmaStage = 5;
                m.vig = int(l); m.vigStage = 6;
            } else m.dma = int(l);
            out.usesDma = true;
        }
    }
    return true;
}

// Conventional Y'CbCr->RGB inverse matrices rounded to signed S4.9.
// The CSC10 block normalizes both 8 and 10 bit samples to the 10 bit domain.
inline const int16_t *csc(const Video &v) {
    static constexpr int16_t k601[2][9] = {
        {596,0,817,596,-201,-416,596,1033,0}, {512,0,718,512,-176,-366,512,907,0}};
    static constexpr int16_t k709[2][9] = {
        {596,0,918,596,-109,-273,596,1082,0}, {512,0,806,512,-96,-240,512,950,0}};
    static constexpr int16_t k2020[2][9] = {
        {596,0,860,596,-96,-333,596,1097,0}, {512,0,755,512,-84,-293,512,963,0}};
    return v.matrix==601 ? k601[v.full] : v.matrix==2020 ? k2020[v.full] : k709[v.full];
}
} // namespace pad_dpu
