// SPDX-License-Identifier: BSD-2-Clause-Patent
// From a RAW10 Bayer frame (BGGR) to the 1280x720 YUY2 picture of the virtual camera, with exposure and white balance. No kernel calls: tests/pad_camera_picture.cpp
// runs it on the computer. It replaces the converter of PadCamera.cpp, which measured whole 8-bit steps: a dim room averages 1 to 4 of them, so the white balance
// never ran (pictures stayed green) and most of the range was lost.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace pad_camera {
constexpr uint32_t kWidth = 1280, kHeight = 720;
constexpr uint32_t kMinExposure = 24, kMinGain = 64, kMaxGain = 1024, kMinDigital = 256, kMaxDigital = 768;

struct Settings {
    uint32_t exposure;          // sensor lines
    uint32_t gain;              // sensor gain, 64 = 1x
    uint32_t digital;           // gain after the sensor, 256 = 1x
    uint32_t red, blue;         // white balance, 256 = 1x
};
struct Measured {
    uint32_t red, green, blue;  // mean of the raw picture, 10 bits after the black level, x16
    uint32_t balanceRed, balanceGreen, balanceBlue;     // the same over the parts that are neither black nor clipped
    uint32_t balanceCount;
    uint32_t lumaMin, lumaMax, sharpness;
};
struct Tables {
    uint8_t gamma[1024];
    uint16_t column[kWidth];
    uint32_t sourceWidth;
    bool mirror, ready;
};

// White balance of a grey surface, from pictures of this tablet's cameras under a room lamp (2026-12-24).
constexpr uint32_t kFrontRed = 420, kFrontBlue = 410, kRearRed = 580, kRearBlue = 640;

inline uint32_t clampTo(uint32_t v, uint32_t low, uint32_t high) { return v < low ? low : v > high ? high : v; }
inline uint8_t byte(int32_t v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }

// `gamma256` is the 8-bit curve of PadCamera.cpp; the steps between its entries are filled in.
inline void prepare(Tables &t, const uint8_t *gamma256, uint32_t sourceWidth, bool mirror) {
    if (t.ready && t.sourceWidth == sourceWidth && t.mirror == mirror) return;
    for (uint32_t i = 0; i < 1024; ++i) {
        const uint32_t a = gamma256[i >> 2], b = gamma256[i >> 2 < 255 ? (i >> 2) + 1 : 255];
        t.gamma[i] = uint8_t(a + ((b - a) * (i & 3) + 2) / 4);
    }
    for (uint32_t x = 0; x < kWidth; ++x) {
        uint32_t at = ((mirror ? kWidth - 1 - x : x) * sourceWidth / kWidth) & ~1u;
        t.column[x] = uint16_t(at + 4 <= sourceWidth ? at : sourceWidth - 4);
    }
    t.sourceWidth = sourceWidth;
    t.mirror = mirror;
    t.ready = true;
}

inline int32_t msb(const uint8_t *row, uint32_t x) { return row[(x >> 2) * 5 + (x & 3)]; }

// soften: four Bayer cells for one output pixel instead of one, half the noise. For dim light.
inline void convert(const Tables &t, const uint8_t *raw, uint32_t width, uint32_t height, uint32_t stride, const Settings &s, bool soften,
                    bool measureSharpness, uint8_t *yuy2, Measured &m) {
    uint32_t crop = width * 9 / 16;
    if (crop > height) crop = height;
    crop &= ~1u;
    const uint32_t top = ((height - crop) / 2) & ~1u;
    const int32_t gainR = int32_t((s.red * s.digital) >> 8), gainG = int32_t(s.digital), gainB = int32_t((s.blue * s.digital) >> 8);
    uint64_t sumR = 0, sumG = 0, sumB = 0, goodR = 0, goodG = 0, goodB = 0, sharp = 0;
    uint32_t count = 0, good = 0, sharpCount = 0;
    m.lumaMin = 255;
    m.lumaMax = 0;
    for (uint32_t oy = 0; oy < kHeight; ++oy) {
        uint32_t sy = (top + oy * crop / kHeight) & ~1u;
        if (sy + 4 > height) sy = height - 4;
        const uint8_t *r0 = raw + size_t(sy) * stride, *r1 = r0 + stride, *r2 = r1 + stride, *r3 = r2 + stride;
        uint8_t *out = yuy2 + size_t(oy) * kWidth * 2;
        const bool sample = (oy & 15) == 0, sharpRow = measureSharpness && oy >= 180 && oy < 540 && (oy & 3) == 0;
        int32_t before = -1;
        for (uint32_t ox = 0; ox < kWidth; ox += 2) {
            int32_t red[2], green[2], blue[2];
            for (uint32_t k = 0; k < 2; ++k) {
                const uint32_t x = t.column[ox + k];
                int32_t r, g, b;        // 10 bits after the black level of 16 (8 bits)
                if (soften) {
                    b = msb(r0, x) + msb(r0, x + 2) + msb(r2, x) + msb(r2, x + 2) - 64;
                    r = msb(r1, x + 1) + msb(r1, x + 3) + msb(r3, x + 1) + msb(r3, x + 3) - 64;
                    g = ((msb(r0, x + 1) + msb(r0, x + 3) + msb(r1, x) + msb(r1, x + 2) + msb(r2, x + 1) + msb(r2, x + 3) + msb(r3, x) + msb(r3, x + 2)) >> 1) - 64;
                } else {
                    b = (msb(r0, x) - 16) * 4;
                    r = (msb(r1, x + 1) - 16) * 4;
                    g = (msb(r0, x + 1) + msb(r1, x) - 32) * 2;
                }
                // Measured before negative values are cut off: noise around black would lift the mean of the darker colours otherwise.
                if (sample && !k && (ox & 31) == 0) {
                    sumR += uint32_t(r + 64); sumG += uint32_t(g + 64); sumB += uint32_t(b + 64);
                    ++count;
                    if (g >= 8 && r < 880 && g < 880 && b < 880) { goodR += uint32_t(r + 64); goodG += uint32_t(g + 64); goodB += uint32_t(b + 64); ++good; }
                }
                if (r < 0) r = 0;
                if (g < 0) g = 0;
                if (b < 0) b = 0;
                if (sharpRow && !k && ox >= 320 && ox < 960 && (ox & 3) == 0) {
                    const int32_t g8 = g >> 2;
                    if (before >= 0) { sharp += uint32_t((g8 - before) * (g8 - before)); ++sharpCount; }
                    before = g8;
                }
                const int32_t lr = r * gainR >> 8, lg = g * gainG >> 8, lb = b * gainB >> 8;
                red[k] = t.gamma[lr > 1023 ? 1023 : lr];
                green[k] = t.gamma[lg > 1023 ? 1023 : lg];
                blue[k] = t.gamma[lb > 1023 ? 1023 : lb];
            }
            // BT.601 RGB -> YUY2 (Y0 U Y1 V). macOS reads 'yuvs' as video range (Y 16..235, UV 16..240).
            const int32_t y0 = 16 + ((77 * red[0] + 150 * green[0] + 29 * blue[0]) * 220 >> 16);
            const int32_t y1 = 16 + ((77 * red[1] + 150 * green[1] + 29 * blue[1]) * 220 >> 16);
            const int32_t rm = (red[0] + red[1]) >> 1, gm = (green[0] + green[1]) >> 1, bm = (blue[0] + blue[1]) >> 1;
            out[ox * 2] = byte(y0);
            out[ox * 2 + 1] = byte(((-43 * rm - 85 * gm + 128 * bm) * 225 >> 16) + 128);
            out[ox * 2 + 2] = byte(y1);
            out[ox * 2 + 3] = byte(((128 * rm - 107 * gm - 21 * bm) * 225 >> 16) + 128);
            if (sample && (ox & 31) == 0) {
                if (uint32_t(y0) < m.lumaMin) m.lumaMin = uint32_t(y0);
                if (uint32_t(y0) > m.lumaMax) m.lumaMax = uint32_t(y0);
            }
        }
    }
    auto mean = [](uint64_t sum, uint32_t n) { const uint32_t v = n ? uint32_t(sum * 16 / n) : 0; return v > 1024 ? v - 1024 : 0; };
    m.red = mean(sumR, count); m.green = mean(sumG, count); m.blue = mean(sumB, count);
    m.balanceRed = mean(goodR, good); m.balanceGreen = mean(goodG, good); m.balanceBlue = mean(goodB, good);
    m.balanceCount = good;
    m.sharpness = sharpCount > 64 ? uint32_t(sharp * 16 / sharpCount) : 0;
}

// One step of exposure and white balance after a frame. frameLines: the exposure that still gives 30 frames a second. In dim light it may grow to twice that,
// which slows the camera to 15 frames a second, as phones do.
inline void adjust(Settings &s, const Measured &m, uint32_t frameLines, bool rear) {
    const uint32_t longest = 2 * frameLines;
    if (m.balanceCount >= 64 && m.balanceRed && m.balanceBlue) {
        // Half of what makes the picture grey on average, half of what a grey surface needs: a brown wall must not turn blue.
        const uint32_t red = (clampTo(m.balanceGreen * 256 / m.balanceRed, 256, 800) + (rear ? kRearRed : kFrontRed)) / 2;
        const uint32_t blue = (clampTo(m.balanceGreen * 256 / m.balanceBlue, 256, 800) + (rear ? kRearBlue : kFrontBlue)) / 2;
        s.red = (s.red * 7 + red + 4) / 8;
        s.blue = (s.blue * 7 + blue + 4) / 8;
    }
    // The mean of green after the digital gain: 34 to 72 of 255 is a good exposure, as in the original.
    const uint32_t level = uint32_t(uint64_t(m.green) * s.digital >> 8);
    if (level < 34 * 64) {
        if (s.exposure < frameLines) s.exposure = clampTo(s.exposure * 5 / 4 + 32, kMinExposure, frameLines);
        else if (s.gain < kMaxGain / 2) s.gain = clampTo(s.gain * 5 / 4 + 16, kMinGain, kMaxGain / 2);
        else if (s.exposure < longest) s.exposure = clampTo(s.exposure * 5 / 4, frameLines, longest);
        else if (s.gain < kMaxGain) s.gain = clampTo(s.gain * 5 / 4, kMinGain, kMaxGain);
        else s.digital = clampTo(s.digital * 9 / 8 + 8, kMinDigital, kMaxDigital);
    } else if (level > 72 * 64) {
        if (s.digital > kMinDigital) s.digital = clampTo(s.digital * 7 / 8, kMinDigital, kMaxDigital);
        else if (s.gain > kMaxGain / 2) s.gain = clampTo(s.gain * 4 / 5, kMaxGain / 2, kMaxGain);
        else if (s.exposure > frameLines) s.exposure = clampTo(s.exposure * 4 / 5, frameLines, longest);
        else if (s.gain > kMinGain) s.gain = clampTo(s.gain * 4 / 5, kMinGain, kMaxGain);
        else s.exposure = clampTo(s.exposure * 4 / 5, kMinExposure, longest);
    }
}
} // namespace pad_camera
