// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang++ -std=c++17 -O2 -fsanitize=address,undefined -I package tests/pad_camera_picture.cpp -o /tmp/t && /tmp/t
#include "PadCameraPicture.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
using namespace pad_camera;

// A wall of grey stripes with a brown lower half, seen by a sensor whose red and blue are weaker than green.
struct Scene { double light, red, blue; };
static std::vector<uint8_t> shoot(const Scene &c, const Settings &s, uint32_t w, uint32_t h, uint32_t stride, unsigned seed) {
    std::vector<uint8_t> raw(size_t(stride) * h, 0);        // exactly the size the driver reserves: the sanitizer sees a read past it
    std::minstd_rand rng(seed);
    std::normal_distribution<double> normal;
    for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
        const bool brown = y > h / 2;
        const double grey = 0.15 + 0.7 * ((x * 8 / w) / 7.0);
        const int colour = (y & 1) ? ((x & 1) ? 0 : 1) : ((x & 1) ? 1 : 2);     // BGGR
        const double tint = colour == 0 ? c.red * (brown ? 1.2 : 1) : colour == 2 ? c.blue * (brown ? 0.6 : 1) : 1;
        const double electrons = c.light * grey * tint * s.exposure / 2400.0;
        const double value = 16 + (electrons + normal(rng) * std::sqrt(electrons + 4)) * (s.gain / 64.0) / 16.0;
        raw[size_t(y) * stride + (x >> 2) * 5 + (x & 3)] = uint8_t(value < 0 ? 0 : value > 255 ? 255 : value);
    }
    return raw;
}
int main() {
    uint8_t curve[256];
    for (int i = 0; i < 256; ++i) curve[i] = uint8_t(std::lround(255 * std::pow(i / 255.0, 1 / 2.2)));
    std::vector<uint8_t> out(kWidth * kHeight * 2);
    static Tables t;
    for (int rear = 0; rear < 2; ++rear) for (double light : {12.0, 60.0, 4000.0}) {
        const uint32_t w = rear ? 1920 : 3264, h = rear ? 1080 : 2448, stride = w * 5 / 4, lines = rear ? 3100 : 2420;
        const Scene scene = {light, 256.0 / (rear ? 640 : 430), 256.0 / (rear ? 700 : 400)};
        Settings s = {rear ? 2400u : 2000u, 256, 256, rear ? kRearRed : kFrontRed, rear ? kRearBlue : kFrontBlue};
        Measured m{};
        prepare(t, curve, w, !rear);
        std::vector<uint8_t> raw;
        for (int frame = 0; frame < 45; ++frame) {
            if (frame % 3 == 0) raw = shoot(scene, s, w, h, stride, frame + 1);
            convert(t, raw.data(), w, h, stride, s, s.gain >= 256, rear, out.data(), m);
            if (frame % 3 == 2) adjust(s, m, lines, rear);
        }
        // the grey part of the picture
        double u = 0, v = 0, y = 0; long n = 0;
        for (uint32_t row = 40; row < 320; row += 8) for (uint32_t x = 0; x < kWidth; x += 8) {
            const uint8_t *p = &out[(row * kWidth + x) * 2];
            y += p[0]; u += p[1] - 128; v += p[3] - 128; ++n;
        }
        printf("%s light %-5.0f exposure %u gain %u digital %u balance %u/%u  picture y %.0f u %+.1f v %+.1f\n", rear ? "rear " : "front", light, s.exposure, s.gain,
               s.digital, s.red, s.blue, y / n, u / n, v / n);
        assert(s.exposure <= 2 * lines && s.gain <= kMaxGain && s.digital <= kMaxDigital && s.exposure >= kMinExposure);
        assert(std::fabs(u / n) < 8 && std::fabs(v / n) < 8);
        assert(light < 1000 || (s.exposure <= lines && s.digital == kMinDigital));
        assert(light > 13 || s.exposure > lines);
        if (light > 13) assert(y / n > 90 && y / n < 200);
    }
    // black and white frames must stay in range
    for (int fill : {0, 16, 255}) {
        std::vector<uint8_t> raw(2400 * 1080, uint8_t(fill));
        Settings s = {3100, 1024, 768, 580, 640}; Measured m{};
        prepare(t, curve, 1920, false);
        for (int i = 0; i < 40; ++i) { convert(t, raw.data(), 1920, 1080, 2400, s, i & 1, true, out.data(), m); adjust(s, m, 3100, true); }
        assert(m.lumaMin >= 16 && m.lumaMax <= 236);
        if (fill == 0) assert(m.green == 0 && s.red == 580 && s.blue == 640);
    }
    std::vector<uint8_t> raw(4080 * 2448, 40);
    Settings s = {2420, 1024, 256, 420, 410}; Measured m{};
    prepare(t, curve, 3264, true);
    for (int soften = 0; soften < 2; ++soften) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) convert(t, raw.data(), 3264, 2448, 4080, s, soften, false, out.data(), m);
        printf("%s: %.1f ms a frame here\n", soften ? "four cells" : "one cell", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 20);
    }
    // 1080p against 720p: the same scene must have the same colours and lead to the same exposure, in both kinds of light.
    static Large large;
    std::vector<uint8_t> big(kLargeWidth * kLargeHeight * 2 + 1, 0xa5);
    for (int rear = 0; rear < 2; ++rear) for (int soften = 0; soften < 2; ++soften) {
        const uint32_t w = rear ? 1920 : 3264, h = rear ? 1080 : 2448, stride = w * 5 / 4;
        const Scene scene = {600.0, 256.0 / (rear ? 640 : 430), 256.0 / (rear ? 700 : 400)};
        Settings a = {1200, 128, 256, rear ? kRearRed : kFrontRed, rear ? kRearBlue : kFrontBlue}, b = a;
        const auto frame = shoot(scene, a, w, h, stride, 5);
        Measured one{}, two{};
        prepare(t, curve, w, !rear);
        prepareLarge(large, w, !rear);
        convert(t, frame.data(), w, h, stride, a, soften, rear, out.data(), one);
        convertLarge(t, large, frame.data(), w, h, stride, a, soften, rear, big.data(), two);
        assert(big.back() == 0xa5);
        double small[3] = {}, wide[3] = {};
        for (uint32_t y = 0; y < 720; ++y) for (uint32_t x = 0; x < 1280; x += 2) {
            const uint8_t *p = &out[(y * 1280 + x) * 2];
            small[0] += (p[0] + p[2]) / 2.0; small[1] += p[1]; small[2] += p[3];
        }
        for (uint32_t y = 0; y < 1080; ++y) for (uint32_t x = 0; x < 1920; x += 2) {
            const uint8_t *p = &big[(y * 1920 + x) * 2];
            wide[0] += (p[0] + p[2]) / 2.0; wide[1] += p[1]; wide[2] += p[3];
        }
        for (int i = 0; i < 3; ++i) { small[i] /= 720 * 640; wide[i] /= 1080 * 960; assert(std::fabs(small[i] - wide[i]) < 3); }
        printf("1080p %s %s: y %.1f/%.1f u %.1f/%.1f v %.1f/%.1f green %u/%u\n", rear ? "rear" : "front", soften ? "dim" : "bright",
               small[0], wide[0], small[1], wide[1], small[2], wide[2], one.green, two.green);
        assert(std::abs(int(one.green) - int(two.green)) < int(one.green / 10 + 32));
        adjust(a, one, 3100, rear);
        adjust(b, two, 3100, rear);
        assert(a.exposure == b.exposure && a.gain == b.gain && std::abs(int(a.red) - int(b.red)) < 12);
    }
    {   // detail: stripes two sensor pixels wide are kept at 1080p; the pattern of the sensor itself is not
        std::vector<uint8_t> stripes(2400 * 1080), flat(2400 * 1080, 120);
        for (uint32_t y = 0; y < 1080; ++y) for (uint32_t x = 0; x < 1920; ++x) stripes[y * 2400 + (x >> 2) * 5 + (x & 3)] = (x & 2) ? 160 : 40;
        Settings s = {1200, 128, 256, 256, 256}; Measured m{};
        prepare(t, curve, 1920, false); prepareLarge(large, 1920, false);
        const auto swing = [&] { int low = 255, high = 0; for (uint32_t x = 8; x < 64; ++x) { const int v = big[(540 * 1920 + x) * 2]; low = std::min(low, v); high = std::max(high, v); } return high - low; };
        convertLarge(t, large, stripes.data(), 1920, 1080, 2400, s, false, true, big.data(), m);
        assert(swing() > 40);
        convertLarge(t, large, flat.data(), 1920, 1080, 2400, s, false, true, big.data(), m);
        assert(swing() == 0);
    }
    prepare(t, curve, 3264, true); prepareLarge(large, 3264, true);
    for (int soften = 0; soften < 2; ++soften) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) convertLarge(t, large, raw.data(), 3264, 2448, 4080, s, soften, false, big.data(), m);
        printf("1080p %s: %.1f ms a frame here\n", soften ? "four cells" : "own place", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 20);
    }
    puts("ok");
}
