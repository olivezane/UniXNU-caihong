// SPDX-License-Identifier: BSD-2-Clause-Patent
// How the tablet is held, from the accelerometer. Pure code: tests/pad_orient.cpp runs it on the computer.
//
// Axes. The panel is landscape by itself (live.dts: two DSI halves of 1500 x 2120, 250 x 177 mm) and Android's natural position is portrait
// (ro.surface_flinger.primary_display_orientation=ORIENTATION_270). The hardware logs of this tablet show about (+8.9, 0, +3.9) m/s2 while it
// stands in front of its owner in landscape and (0, 0, +9.8) while it lies on its back. So +X is the upper edge of the landscape picture and
// +Y its left edge.
//
// Angles are those of macOS. SkyLight (26C91, _WSHIDUpdateCursorLocationToDeviceScaledPoint) turns a point of the panel by 90 into
// (1 - y, x): the picture stands upright when the left edge of the panel is up.
#pragma once
#include <stdint.h>

struct PadOrient {
    int shown = 0;              // the angle that is reported: 0, 90, 180, 270
    int wanted = -1;
    uint64_t wantedMs = 0;      // since when the tablet is held this way
    uint64_t lastMs = 0;        // the last sample
    uint64_t holdMs = 0;        // no turn before this time
};

// Own choices, not from the stock firmware: sns_device_orient.json has its numbers only as param0 to param7.
constexpr int32_t kPadOrientFlat = 8000;            // milli m/s2 across the screen: lies on a table, the picture stays
constexpr int32_t kPadOrientAxis = 5000;            // the edge that is up must see at least this
constexpr int64_t kPadOrientMin = 7000, kPadOrientMax = 13000;  // the whole length: outside it the tablet is being moved
constexpr uint64_t kPadOrientSettleMs = 600;        // held like this for so long (the sensor sends five samples a second)
constexpr uint64_t kPadOrientHoldMs = 1000;         // between two turns
constexpr uint64_t kPadOrientGapMs = 1000;          // a longer pause between samples starts again

// The angle for one sample, or -1: flat, moving, or too close to the diagonal.
static inline int padOrientOf(int32_t x, int32_t y, int32_t z)
{
    const int64_t ax = x < 0 ? -int64_t(x) : x, ay = y < 0 ? -int64_t(y) : y, az = z < 0 ? -int64_t(z) : z;
    const int64_t square = ax * ax + ay * ay + az * az;
    if (az > kPadOrientFlat || square < kPadOrientMin * kPadOrientMin || square > kPadOrientMax * kPadOrientMax) return -1;
    const int64_t most = ax > ay ? ax : ay, other = ax > ay ? ay : ax;
    if (most < kPadOrientAxis || most * 5 < other * 8) return -1;       // within 32 degrees of an edge
    if (ax > ay) return x > 0 ? 0 : 180;
    return y > 0 ? 90 : 270;
}

static inline int padOrientSample(PadOrient &s, int32_t x, int32_t y, int32_t z, uint64_t ms)
{
    const int held = padOrientOf(x, y, z);
    if (held != s.wanted || ms - s.lastMs > kPadOrientGapMs) s.wantedMs = ms;
    s.wanted = held;
    s.lastMs = ms;
    if (held >= 0 && held != s.shown && ms - s.wantedMs >= kPadOrientSettleMs && ms >= s.holdMs) {
        s.shown = held;
        s.holdMs = ms + kPadOrientHoldMs;
    }
    return s.shown;
}

// Landscape at once, as with the keyboard attached. What comes next has to settle again.
static inline void padOrientReset(PadOrient &s, uint64_t ms)
{
    s.shown = 0;
    s.wanted = -1;
    s.holdMs = ms + kPadOrientHoldMs;
}

// SkyLight (26C91, WSHIDDisplayEventListener::rotation_callback_handler) reads the tilt about Z of an orientation event and shows
// 270 for 60..120, 180 for 150..210, 90 for 240..300 and 0 for the rest.
static inline int padOrientTilt(int angle) { return (360 - angle) % 360; }

// The first byte of the command for the grip zones: nvt_mode_switch of the stock touch driver sends 0x7a, 0x7c, 0x7b for portrait,
// landscape and landscape the other way round.
static inline uint8_t padOrientGrip(int angle) { return angle == 0 ? 0x7c : angle == 180 ? 0x7b : 0x7a; }

// Left and right change places as in the stock resourcemanager.xml (smartpa_rotation_cmd_mapping): not for Android's 0 and 90, which are
// 90 and 0 here, but for its 180 and 270, which are 270 and 180 here.
static inline bool padOrientSwapSides(int angle) { return angle >= 180; }

// macOS turns the position of the pen by itself, but not the direction it leans to.
static inline void padOrientLean(int angle, int &x, int &y)
{
    const int a = x, b = y;
    if (angle == 90) { x = -b; y = a; }
    else if (angle == 180) { x = -a; y = -b; }
    else if (angle == 270) { x = b; y = -a; }
}
