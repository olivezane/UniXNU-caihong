// package/PadOrient.h and orientTick() of package/PadSensors.cpp (orient.inc, cut out by test_pad_orient.py) with a tablet that is turned.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include "PadOrient.h"

static bool cover, asleep, refuse;
static std::vector<int> told;
extern "C" bool opd2404_orientation_hid_publish(int angle) { if (refuse) return false; told.push_back(angle); return true; }
extern "C" bool opd2404_cover_wired(void) { return cover; }
extern "C" bool opd2404_gop_asleep(void) { return asleep; }
#include "orient.inc"

static uint64_t now = 1000000;
// Held for so long: a sample every 200 ms as the sensor sends them, the thread every 50 ms.
static void hold(int x, int y, int z, int ms)
{
    for (int i = 0; i < ms; i += 50, now += 50) {
        if (i % 200 == 0 && gRotate) padOrientSample(gOrient, x, y, z, now);
        orientTick(now);
    }
}
static int angle() { return gAngle; }

int main()
{
    // The samples in this tablet's logs.
    assert(padOrientOf(8900, 0, 3900) == 0);
    assert(padOrientOf(0, 0, 9820) == -1 && padOrientOf(-240, 150, -9760) == -1);
    assert(padOrientOf(5500, 0, 8300) == -1);                       // nearly flat, held in the lap
    // The left edge up is 90, as SkyLight turns: a point near the left edge of the panel must come out at the top.
    assert(padOrientOf(0, 8900, 3900) == 90 && padOrientOf(-8900, 0, 3900) == 180 && padOrientOf(0, -8900, 3900) == 270);
    for (int a : {0, 90, 180, 270}) {
        const double x = 0.5, y = 0.5, dx = a == 90 ? -0.4 : a == 270 ? 0.4 : 0, dy = a == 0 ? -0.4 : a == 180 ? 0.4 : 0;   // the edge that is up
        const double px = x + dx, py = y + dy;
        const double sy = a == 0 ? py : a == 90 ? px : a == 180 ? 1 - py : 1 - px;     // SkyLight: (1-y,x), (1-x,1-y), (y,1-x)
        assert(sy < 0.2);
        // What SkyLight makes of the tilt: the ranges of rotation_callback_handler.
        const int t = padOrientTilt(a);
        assert(a == (t >= 60 && t <= 120 ? 270 : t >= 150 && t <= 210 ? 180 : t >= 240 && t <= 300 ? 90 : 0));
        // The lean turns as the position does.
        int lx = 10, ly = 3;
        padOrientLean(a, lx, ly);
        const int want[4][2] = {{10, 3}, {-3, 10}, {-10, -3}, {3, -10}};
        assert(lx == want[a / 90][0] && ly == want[a / 90][1]);
    }
    assert(padOrientOf(6500, 6500, 3000) == -1);                    // the diagonal
    assert(padOrientOf(20000, 0, 0) == -1 && padOrientOf(3000, 0, 0) == -1);    // shaken, falling
    assert(padOrientOf(INT32_MIN, INT32_MIN, INT32_MIN) == -1);
    assert(padOrientGrip(0) == 0x7c && padOrientGrip(180) == 0x7b && padOrientGrip(90) == 0x7a && padOrientGrip(270) == 0x7a);
    assert(!padOrientSwapSides(0) && !padOrientSwapSides(90) && padOrientSwapSides(180) && padOrientSwapSides(270));

    hold(0, 8900, 3900, 5000);
    assert(told.empty() && angle() == 0);                           // switched off: no sensor at all
    gRotate = 1;
    hold(8900, 0, 3900, 100);
    assert(told == std::vector<int>({0}));                          // the sensor appears, landscape
    hold(8900, 0, 3900, 2000);
    assert(told.size() == 1);
    hold(0, 8900, 3900, 400);
    assert(angle() == 0);                                           // not at once
    hold(0, 8900, 3900, 600);
    assert(angle() == 90 && told.back() == 90);
    hold(0, 0, 9800, 5000);
    assert(angle() == 90);                                          // put on the table
    for (int i = 0; i < 20; ++i) { hold(8900, 0, 3900, 400); hold(0, 8900, 3900, 200); }
    assert(angle() == 90 && told.size() == 2);                      // wobbles
    hold(-8900, 0, 3900, 1000); assert(angle() == 180);
    hold(0, -8900, 3900, 900); hold(0, -8900, 3900, 700); assert(angle() == 270);
    padOrientSample(gOrient, 8900, 0, 3900, now); now += 5000;      // the sensor was silent: one sample after it is not enough
    padOrientSample(gOrient, 8900, 0, 3900, now); orientTick(now); assert(angle() == 270);
    asleep = true; hold(8900, 0, 3900, 3000); assert(angle() == 270);   // not while the display is off
    asleep = false; hold(8900, 0, 3900, 100); assert(angle() == 0);
    hold(0, 8900, 3900, 2000); assert(angle() == 90);
    cover = true; hold(0, 8900, 3900, 3000); assert(angle() == 0);  // the keyboard is on
    cover = false; hold(0, 8900, 3900, 500); assert(angle() == 0); hold(0, 8900, 3900, 1000); assert(angle() == 90);
    refuse = true; const size_t before = told.size(); hold(-8900, 0, 3900, 2000); assert(angle() == 90 && told.size() == before);
    refuse = false; hold(-8900, 0, 3900, 1100); assert(angle() == 180);   // tried again
    gRotate = 0; hold(0, 8900, 3900, 3000); assert(angle() == 0 && told.back() == 0);     // switched off: landscape, and it stays
    puts("ok");
}
