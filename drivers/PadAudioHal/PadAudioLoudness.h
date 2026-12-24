// SPDX-License-Identifier: BSD-2-Clause-Patent
// Extra level for the speakers. The amplifiers run with the settings of the stock firmware, but Android adds Dolby's gain behind its volume curve and macOS adds
// nothing, so the same music was quieter here. Up to 6 dB, less towards the lowest volume (which was right as it is), and a limiter that turns loud parts down
// instead of clipping them. Plain C: tests/pad_audio_loudness.c runs it on the computer.
#pragma once
#include <math.h>
#include <stdint.h>

#define PAD_LOUDNESS_DB 6.0f
#define PAD_LOUDNESS_CEILING 0.96f
#define PAD_LOUDNESS_CHUNK 512u         /* frames looked at together */
#define PAD_LOUDNESS_ATTACK (1.0f / 48) /* how fast the level may fall ahead of a peak: over 1 ms */
#define PAD_LOUDNESS_RELEASE (1.0f / 9600) /* and rise after it: over 0.2 s */

typedef struct { float level; } PadLoudness;    /* 1 = not limited */

static inline float padLoudnessGain(float volume) {
    const float part = volume >= 0.5f ? 1.0f : volume <= 0.0f ? 0.0f : volume * 2.0f;
    return powf(10.0f, PAD_LOUDNESS_DB * part / 20.0f);
}

/* Writes for each of `frames` (at most PAD_LOUDNESS_CHUNK) frames of `stereo` the factor that includes `gain` and keeps the result below the ceiling. */
static inline void padLoudnessFactors(PadLoudness *s, const float *stereo, uint32_t frames, float gain, float *factor) {
    for (uint32_t i = 0; i < frames; ++i) {
        const float l = fabsf(stereo[2 * i]) * gain, r = fabsf(stereo[2 * i + 1]) * gain, peak = l > r ? l : r;
        factor[i] = peak > PAD_LOUDNESS_CEILING ? PAD_LOUDNESS_CEILING / peak : 1.0f;
    }
    for (uint32_t i = frames; i-- > 1;) {       /* fall before the peak arrives, as far as this chunk reaches */
        const float before = factor[i] + PAD_LOUDNESS_ATTACK;
        if (factor[i - 1] > before) factor[i - 1] = before;
    }
    float level = s->level > 0.0f && s->level <= 1.0f ? s->level : 1.0f;
    for (uint32_t i = 0; i < frames; ++i) {
        level += PAD_LOUDNESS_RELEASE;
        if (level > factor[i]) level = factor[i];
        factor[i] = level * gain;
    }
    s->level = level;
}
