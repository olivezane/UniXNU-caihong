// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface temperature and CPU limits as the stock firmware (OPD2404_17.0.0.101) has them. Only arithmetic, no hardware.
#ifndef OPD2404_PAD_SHELL_TEMP_H
#define OPD2404_PAD_SHELL_TEMP_H

#include <stdint.h>

constexpr int32_t kPadShellNone = INT32_MIN;
constexpr unsigned kPadShellSensors = 6;

// live.dts, vadc@9000: SID << 8 | channel. Same order as "thermal_zone" in horae_SM8650_CAIHONG.conf.
constexpr uint16_t kPadShellChannel[kPadShellSensors] = {
    0x144, // skin-msm-therm
    0x147, // pa-therm-1
    0x14a, // pa-therm-2
    0x14d, // svooc_mos_btb_usr
    0x146, // wlan-therm
    0x148, // rear-tof-therm
};

// qcom-vadc-common.ko, table at .rodata+8 for qcom_vadc7_scale_hw_calib_therm: resistance in ohm, one entry every
// 1.024 degrees. Only the part from -10.24 to 105.472 degrees is here; outside of it a reading counts as wrong.
constexpr int32_t kPadThermFirstMc = -10240, kPadThermStepMc = 1024;
constexpr int32_t kPadThermOhm[] = {
    624032, 588982, 556100, 525239, 496264, 469050, 443480, 419448, 396851, 375597, 355598, 336775, 319052, 302359, 286630,
    271806, 257829, 244646, 232209, 220471, 209390, 198926, 189040, 179698, 170868, 162519, 154622, 147150, 140079, 133385,
    127046, 121042, 115352, 109960, 104848, 100000, 95402, 91038, 86897, 82965, 79232, 75686, 72316, 69114, 66070, 63176,
    60423, 57804, 55312, 52940, 50681, 48531, 46482, 44530, 42670, 40897, 39207, 37595, 36057, 34590, 33190, 31853, 30577,
    29358, 28194, 27082, 26020, 25004, 24033, 23104, 22216, 21367, 20554, 19776, 19031, 18318, 17636, 16982, 16355, 15755,
    15180, 14628, 14099, 13592, 13106, 12640, 12192, 11762, 11350, 10954, 10574, 10209, 9858, 9521, 9197, 8886, 8587, 8299,
    8023, 7757, 7501, 7254, 7017, 6789, 6570, 6358, 6155, 5959, 5770, 5588, 5412, 5243, 5080, 4923,
};
constexpr unsigned kPadThermCount = sizeof(kPadThermOhm) / sizeof(kPadThermOhm[0]);

// ADC code to 0.001 degree, as qcom_vadc7_scale_hw_calib_therm does it (100 kOhm pull-up, full scale 0x4000).
inline int32_t padThermMc(uint16_t code)
{
    if (!code || (code & 0xc000u)) return kPadShellNone;
    const int64_t ohm = int64_t(code) * 100000 / (0x4000 - code);
    if (ohm > kPadThermOhm[0] || ohm < kPadThermOhm[kPadThermCount - 1]) return kPadShellNone;
    unsigned i = 1;
    while (i + 1 < kPadThermCount && ohm < kPadThermOhm[i]) ++i;
    const int32_t above = kPadThermOhm[i - 1], below = kPadThermOhm[i];
    return kPadThermFirstMc + int32_t(i - 1) * kPadThermStepMc +
           int32_t(kPadThermStepMc * (ohm - above) / (below - above));
}

// horae_SM8650_CAIHONG.conf, "23927", shell_temp_fitting_model/default: front, frame, back. Factors in 1e-6, offset in 0.001 degree.
constexpr unsigned kPadShellFaces = 3;
constexpr int32_t kPadShellFactor[kPadShellFaces][kPadShellSensors] = {
    {   3297, 593698, 1167185, -476494,  -83724, -244409 },
    { 268382, 275746, 1582154, -441280, -290072, -405652 },
    { 425358,  91635, 2012076, -385023, -370734, -769330 },
};
constexpr int32_t kPadShellOffsetMc[kPadShellFaces] = { -103, -934, -1322 };

inline int32_t padShellFitMc(unsigned face, const int32_t sensorMc[kPadShellSensors])
{
    int64_t sum = 0;
    for (unsigned i = 0; i < kPadShellSensors; ++i) {
        if (sensorMc[i] == kPadShellNone) return kPadShellNone;
        sum += int64_t(kPadShellFactor[face][i]) * sensorMc[i];
    }
    return int32_t(sum / 1000000) + kPadShellOffsetMc[face];
}

// system_ext/bin/horae at 0x3b0cc..0x3b3ec: a jump of more than 20 degrees is dropped once; a change of more than
// 0.4 degree a second is averaged with the last two values.
struct PadShellFace {
    int32_t last[2] = {kPadShellNone, kPadShellNone}; // newest first
    bool dropped = false;
};

inline int32_t padShellSmooth(PadShellFace &f, int32_t mc, uint32_t seconds)
{
    if (f.last[0] != kPadShellNone) {
        if (mc - f.last[0] > 20000 && !f.dropped) {
            f.dropped = true;
            return f.last[0];
        }
        const int32_t change = (mc - f.last[0]) / int32_t(seconds ? seconds : 1u);
        if (change > 400 || change < -400) {
            mc = f.last[1] == kPadShellNone ? (mc + f.last[0]) / 2
                                            : int32_t((int64_t(mc) + f.last[0] + f.last[1]) / 3);
        }
    }
    f.dropped = false;
    f.last[1] = f.last[0];
    f.last[0] = mc;
    return mc;
}

// system_ext/etc/horae/horae.conf, thermal_status_model: temp_threshold and temp_threshold_down in degrees. The level
// (tempGear in the battery app) is the place in the list minus one; below the first entry there is none.
constexpr int kPadGears = 21, kPadGearNone = -1;
constexpr uint8_t kPadGearUp[kPadGears]   = {25,27,29,31,33,35,37,39,40,41,43,45,47,49,51,53,55,57,59,61,63};
constexpr uint8_t kPadGearDown[kPadGears] = {23,25,27,29,31,33,35,37,39,40,41,43,45,47,49,51,53,55,57,59,61};

// place: -1 at the start, afterwards the result of the last call. horae at 0x2c1b0.
inline int padGearPlace(int place, int32_t mc)
{
    while (place + 1 < kPadGears && mc >= kPadGearUp[place + 1] * 1000) ++place;
    while (place >= 0 && mc < kPadGearDown[place] * 1000) --place;
    return place;
}

// odm/etc/temperature_profile/sys_thermal_control_config.xml, globalPolicy: tempGear 0..19 to cpulevel.
inline int padGearCpuLevel(int place)
{
    constexpr int8_t level[] = {-1, -1, -1, 0, 0, 2, 2, 2, 3, 5, 6, 7, 9, 11, 11, 11, 11, 11, 11, 11};
    return place < 1 ? -1 : level[place - 1];
}

// The same file, tsensor_feature: no limit below 75 degrees, cpulevel 0 from there on. There is no gap between the two.
constexpr int32_t kPadJunctionLimitMc = 75000;

// The same file, thermal_cpulevel, maxCpuFreq in kHz. Stock order silver, gold, prime, titanium; here in the order of
// PadCpuFreq.cpp: d0 = cpu0-1 silver, d1 = cpu5-6 gold, d2 = cpu7 prime, d3 = cpu2-4 titanium. 0 = no limit.
// Level 11 switches the prime core off and leaves one titanium core; the cores stay on here, the prime core
// at 902400, the lowest stock limit for it.
constexpr unsigned kPadCpuDomains = 4;
constexpr uint32_t kPadCpuLevelKHz[12][kPadCpuDomains] = {
    {      0,       0, 2496000,       0},
    {1920000, 2438400, 2112000, 2438400},
    {1920000, 2438400, 1939200, 2438400},
    {1920000, 2323200, 1708800, 2323200},
    {1689600, 2131200, 1593600, 2131200},
    {1689600, 1920000, 1478400, 1920000},
    {1689600, 1612800, 1363200, 1612800},
    {1248000, 1401600, 1248000, 1401600},
    {1248000, 1286400, 1478400, 1286400},
    {1248000, 1286400, 1132800, 1286400},
    {1248000, 1075200,  902400, 1075200},
    {1017600,  960000,  902400,  960000},
};

inline uint32_t padCpuLevelKHz(int level, unsigned domain)
{
    return level < 0 || level > 11 || domain >= kPadCpuDomains ? 0u : kPadCpuLevelKHz[level][domain];
}

// globalPolicy, gpu, and thermal_gpulevel, maxGpuFreq: level 3 = 500 MHz, level 4 = 366 MHz. 0 = no limit.
inline uint32_t padGearGpuMHz(int place)
{
    const int gear = place - 1;
    return gear < 11 ? 0u : (gear < 14 ? 500u : 366u);
}

// globalPolicy, brightness, is an index into temperature_limit_nit of system_ext/etc/display_brightness_config_common.xml
// (oplus-services.jar, OplusFeatureTemperatureLimitBrightness: getConfigNit looks it up, postProcess lowers only what is
// brighter). In nits, 0 = no limit. Gears 5 to 7 allow 1100 and 800, more than macOS asks for in normal use.
inline uint32_t padGearNits(int place)
{
    constexpr uint16_t nits[] = {0, 0, 0, 0, 0, 1100, 1100, 800, 600, 450, 350, 250, 100, 100, 100, 100, 100, 100, 100, 100};
    return place < 1 || place > 20 ? 0u : nits[place - 1];
}

// Backlight level that gives this many thousandths of a nit, rounded down. The curve rises in both columns.
template <typename Point, unsigned N>
inline uint32_t padLevelForMilliNits(const Point (&curve)[N], uint32_t milliNits)
{
    for (unsigned i = 0; i + 1u < N; ++i) {
        const Point &a = curve[i], &b = curve[i + 1u];
        if (milliNits < b.realMilliNits) {
            if (milliNits <= a.realMilliNits) return a.blLevel;
            return a.blLevel + uint32_t(uint64_t(milliNits - a.realMilliNits) * (b.blLevel - a.blLevel) /
                                        (b.realMilliNits - a.realMilliNits));
        }
    }
    return curve[N - 1u].blLevel;
}

// Lower of two limits, 0 = none.
inline uint32_t padLowerCap(uint32_t a, uint32_t b)
{
    return !a ? b : (!b || a < b ? a : b);
}

#endif
