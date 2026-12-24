// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang -O2 -fsanitize=address,undefined -I drivers/PadAudioHal tests/pad_audio_loudness.c -lm -o /tmp/t && /tmp/t
#include "PadAudioLoudness.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static float in[2 * 48000], out[2 * 48000];
static void run(PadLoudness *s, float gain, uint32_t block) {
    float f[PAD_LOUDNESS_CHUNK];
    for (uint32_t at = 0; at < 48000; at += block) {
        const uint32_t n = 48000 - at < block ? 48000 - at : block;
        padLoudnessFactors(s, in + 2 * at, n, gain, f);
        for (uint32_t i = 0; i < n; ++i) { out[2 * (at + i)] = in[2 * (at + i)] * f[i]; out[2 * (at + i) + 1] = in[2 * (at + i) + 1] * f[i]; }
    }
}
static float rms(const float *p) { double e = 0; for (int i = 0; i < 96000; ++i) e += p[i] * p[i]; return (float)sqrt(e / 96000); }
int main(void) {
    const float volumes[] = {0, 0.0625f, 0.31f, 0.5f, 0.75f, 1};
    float last = -200;
    for (int i = 0; i < 6; ++i) {
        const float r = 1 - volumes[i], db = -63.5f * r * r, now = db + 20 * log10f(padLoudnessGain(volumes[i]));
        printf("volume %3.0f %%: %6.1f dB -> %6.1f dB\n", volumes[i] * 100, db, now); assert(now > last); last = now;
    }
    for (uint32_t block = 1; block <= PAD_LOUDNESS_CHUNK; block = block * 2 + 1) {
        PadLoudness s = {1};
        for (int i = 0; i < 48000; ++i) in[2 * i] = in[2 * i + 1] = 0.4f * sinf(i * 0.0576f);       // quiet enough: exactly the gain, nothing else
        run(&s, 2.0f, block); for (int i = 0; i < 96000; ++i) assert(fabsf(out[i] - 2 * in[i]) < 1e-6f);
        srand(3); for (int i = 0; i < 96000; ++i) in[i] = ((rand() % 2001) / 1000.0f - 1) * (i % 9000 < 700 ? 1.0f : 0.2f);  // bursts at full level
        run(&s, 2.0f, block); for (int i = 0; i < 96000; ++i) assert(fabsf(out[i]) <= PAD_LOUDNESS_CEILING + 1e-5f);
    }
    // a steady full-level tone must stay a tone: distortion against the best fitting sine
    PadLoudness s = {1};
    for (int i = 0; i < 48000; ++i) in[2 * i] = in[2 * i + 1] = 0.9f * sinf(i * 0.0576f);
    run(&s, 2.0f, PAD_LOUDNESS_CHUNK); run(&s, 2.0f, PAD_LOUDNESS_CHUNK);
    double a = 0, b = 0, c = 0; for (int i = 0; i < 96000; ++i) { a += in[i] * out[i]; b += in[i] * in[i]; }
    for (int i = 0; i < 96000; ++i) { const double d = out[i] - a / b * in[i]; c += d * d; }
    printf("full-level tone: %.2f %% distortion (cut off instead: about 26 %%), level %.2f -> %.2f\n", 100 * sqrt(c / 96000) / rms(out), rms(in), rms(out));
    assert(sqrt(c / 96000) / rms(out) < 0.02);
    puts("ok"); return 0;
}
