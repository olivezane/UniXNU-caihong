// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reads the thermistors behind the case and gives CPU, GPU and backlight the limits of the stock firmware.
// Rules and their stock sources: PadShellTemp.h. Boot argument opd2404-stock-heat: bit 0 = limit from the chip
// temperature, bit 1 = limit from the surface temperature, bit 2 = also for the GPU, bit 3 = also for the brightness.
// Default 15, 0 switches all off. Bits 8 to 15 hold this tempGear (1 to 19) instead of the measured one: test images only.
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include "PadThermal.h"
#include "PadShellTemp.h"

extern "C" bool opd2404_gop_asleep(void) __attribute__((weak_import));
extern "C" void opd2404_backlight_set_cap(uint32_t milliNits) __attribute__((weak_import)); // PadBacklightService.cpp, 0 = none
extern "C" {
volatile uint32_t opd2404_stock_cap_khz[kPadCpuDomains];
volatile uint32_t opd2404_stock_gpu_mhz; // PadA750Dcvs.inc, 0 = none
void opd2404_shell_temp_start(void);
unsigned opd2404_shell_temp_report(char *out, size_t size);
}

namespace {

// live.dts, vadc@9000 (qcom,spmi-adc5-gen3) of the PMK8550: SID 0, SDAM 0 at 0x9000.
constexpr uint32_t kPpidAdc = 0x090u;
// svooc_mos_btb_usr sits on gpio12 of the PM8550 (pinctrl@8800, SID 1, so 0x9300). The ADC node of live.dts sets it
// up through pinctrl-0, svooc_mos_btb_therm_default: bias-disable and bias-high-impedance. pinctrl-spmi-gpio.ko,
// pmic_gpio_config_set, writes 5 to 0x42 and 0 to 0x46 for that. Without it the sensor read -8 degrees on this tablet.
constexpr uint32_t kPpidGpio12 = 0x193u;
constexpr uint8_t kGpioPull = 0x42, kGpioEnable = 0x46, kPullOff = 5;
// Registers and order: qcom-spmi-adc5-gen3.ko, adc5_gen3_do_conversion.
constexpr uint8_t kHandshake = 0x45, kEndStatus = 0x4a, kEndClear = 0x4b, kSid = 0x4f, kPerphChannel = 0x50, kTimer = 0x51,
                  kDigital = 0x52, kFast = 0x53, kChannel = 0x54, kDelay = 0x55, kData = 0x5c, kRequest = 0xe5;

struct Window {
    IOMemoryMap *map;
    volatile uint32_t *va;
};
struct Channel {
    Window read, write;
};
Channel gAdc;

enum Error : uint32_t { kOk, kNoMap, kNoChannel, kNotOurs, kBus, kBusy, kNoEnd, kBadValue };
volatile uint32_t gStarted, gMode = 15, gNits, gError, gOwner = 0xff, gRounds, gFailed, gBadSensor, gGpio = 0xffffu; // gpio12 as found: pull << 8 | enable
volatile int32_t gSensorMc[kPadShellSensors], gFaceMc[kPadShellFaces], gShellMc = kPadShellNone, gPlace = -1, gLevel = -1;

bool mapWindow(Window &w, uint64_t pa, uint64_t size)
{
    IODeviceMemory *mem = IODeviceMemory::withRange(pa, size);
    if (!mem) return false;
    w.map = mem->map(kIOMapAnywhere | kIOMapInhibitCache);
    mem->release();
    if (!w.map) return false;
    w.va = reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress());
    return w.va != nullptr;
}

void unmapWindow(Window &w)
{
    if (w.map) w.map->release();
    w = {};
}

// Same bus access as PadHaptics.cpp: PMIC arbiter v7, one read and one write window per channel.
bool busWait(volatile uint32_t *ch)
{
    for (unsigned i = 0; i < 120u; ++i) {
        const uint32_t status = ch[2];
        if (status) return status == 1u;
        IODelay(10);
    }
    return false;
}

bool readReg(const Channel &c, uint8_t reg, uint8_t &value)
{
    c.read.va[0] = (1u << 27) | (uint32_t(reg) << 4);
    if (!busWait(c.read.va)) return false;
    value = uint8_t(c.read.va[6]);
    return true;
}

bool writeReg(const Channel &c, uint8_t reg, uint8_t value)
{
    c.write.va[4] = value;
    __asm__ volatile("dsb sy" ::: "memory");
    c.write.va[0] = uint32_t(reg) << 4;
    return busWait(c.write.va);
}

void closeChannel(Channel &c)
{
    unmapWindow(c.read);
    unmapWindow(c.write);
}

Error openChannel(uint32_t ppid, Channel &c)
{
    Window core{}, cnfg{};
    Error error = kNoMap;
    int apid = -1;
    if (mapWindow(core, 0x0c400000ULL, 0x3000u) && mapWindow(cnfg, 0x0c42d000ULL, 0x2000u)) {
        const uint32_t count = core.va[1] & 0x7ffu;
        uint32_t owner = 0xffu;
        for (uint32_t i = 0; i < count && i < 1024u; ++i) {
            if (((core.va[0x800u + i] >> 8) & 0xfffu) != ppid) continue;
            const uint32_t o = cnfg.va[i] & 7u;
            if (apid < 0 || o == 0) {
                apid = int(i);
                owner = o;
            }
        }
        gOwner = owner;
        error = apid < 0 ? kNoChannel : (owner ? kNotOurs : kOk); // never write to a channel of another processor
    }
    unmapWindow(core);
    unmapWindow(cnfg);
    if (error != kOk) return error;
    if (!mapWindow(c.read, 0x0c440000ULL + 0x20u * uint32_t(apid), 0x20u) ||
        !mapWindow(c.write, 0x0c500000ULL + 0x1000u * uint32_t(apid), 0x1000u)) {
        closeChannel(c);
        return kNoMap;
    }
    return kOk;
}

// The pin first: with a wrong value of this one sensor the surface temperature comes out far too high.
Error openAdc()
{
    Channel pin{};
    Error error = openChannel(kPpidGpio12, pin);
    if (error != kOk) return error;
    uint8_t pull = 0, enable = 0;
    const bool read = readReg(pin, kGpioPull, pull) && readReg(pin, kGpioEnable, enable);
    if (read) gGpio = uint32_t(pull) << 8 | enable;
    const bool set = read && writeReg(pin, kGpioPull, kPullOff) && writeReg(pin, kGpioEnable, 0) &&
                     readReg(pin, kGpioPull, pull) && readReg(pin, kGpioEnable, enable) &&
                     pull == kPullOff && !(enable & 0x80u);
    closeChannel(pin);
    return set ? openChannel(kPpidAdc, gAdc) : kBus;
}

Error convert(uint16_t channel, uint16_t &code)
{
    uint8_t ready = 0, request = 0xff, digital = 0, fast = 0, delay = 0;
    for (unsigned i = 0;; ++i) {
        if (!readReg(gAdc, kHandshake, ready) || !readReg(gAdc, kRequest, request)) return kBus;
        if (ready == 1u && request == 0u) break;
        if (i == 15u) return kBusy;
        IOSleep(1);
    }
    if (!readReg(gAdc, kDigital, digital) || !readReg(gAdc, kFast, fast) || !readReg(gAdc, kDelay, delay)) return kBus;
    // live.dts: qcom,ratiometric (calibration 1), qcom,hw-settle-time 200 us (2); decimation 1360 (2) and
    // no averaging are the driver's defaults.
    if (!writeReg(gAdc, kSid, uint8_t(channel >> 8)) || !writeReg(gAdc, kPerphChannel, 0x80) || !writeReg(gAdc, kTimer, 0x01) ||
        !writeReg(gAdc, kDigital, uint8_t((digital & 0xc3u) | 1u << 4 | 2u << 2)) ||
        !writeReg(gAdc, kFast, uint8_t((fast & 0x78u) | 0x80u)) || !writeReg(gAdc, kChannel, uint8_t(channel)) ||
        !writeReg(gAdc, kDelay, uint8_t((delay & 0xf0u) | 2u)) || !writeReg(gAdc, kRequest, 1)) return kBus;

    Error error = kNoEnd;
    for (unsigned i = 0; i < 100u; ++i) {
        uint8_t status = 0;
        IOSleep(1);
        if (!readReg(gAdc, kEndStatus, status)) {
            error = kBus;
            break;
        }
        if (status & 1u) {
            error = kOk;
            break;
        }
    }
    uint8_t low = 0, high = 0;
    if (error == kOk && (!readReg(gAdc, kData, low) || !readReg(gAdc, kData + 1, high))) error = kBus;
    const bool cleared = writeReg(gAdc, kEndClear, 1) && writeReg(gAdc, kPerphChannel, 0) && writeReg(gAdc, kRequest, 1);
    if (error == kOk && !cleared) error = kBus;
    code = uint16_t(low | high << 8);
    return error;
}

Error readShell(PadShellFace (&faces)[kPadShellFaces], uint32_t seconds, int32_t &shell)
{
    int32_t mc[kPadShellSensors];
    for (unsigned i = 0; i < kPadShellSensors; ++i) {
        uint16_t code = 0;
        const Error error = convert(kPadShellChannel[i], code);
        mc[i] = error == kOk ? padThermMc(code) : kPadShellNone;
        gSensorMc[i] = mc[i];
        if (mc[i] == kPadShellNone) {
            gBadSensor = i;
            return error == kOk ? kBadValue : error;
        }
    }
    shell = kPadShellNone; // horae takes the hottest of front, frame and back (0x3b550)
    for (unsigned f = 0; f < kPadShellFaces; ++f) {
        const int32_t value = padShellSmooth(faces[f], padShellFitMc(f, mc), seconds);
        gFaceMc[f] = value;
        if (value > shell) shell = value;
    }
    return kOk;
}

void shellThread(void *, wait_result_t)
{
    // How often the stock service reads was not looked up. The surface changes over minutes, so every 5 s is enough.
    constexpr uint32_t kShellEvery = 5, kGiveUpAfter = 6;
    PadShellFace faces[kPadShellFaces];
    int place = -1;
    unsigned failedInARow = 0, skip = 0; // skip: seconds without a try after many failures
    uint64_t lastShellNs = 0;
    bool shellOn = false;
    if (gMode & 2u) {
        gError = openAdc();
        shellOn = gError == kOk;
    }
    for (;;) {
        IOSleep(1000);
        if (&opd2404_gop_asleep && opd2404_gop_asleep()) continue; // clocks are low then, the last limits stay

        if (skip) --skip;
        if (shellOn) {
            uint64_t now = 0;
            absolutetime_to_nanoseconds(mach_absolute_time(), &now);
            const uint64_t seconds = (now - lastShellNs) / 1000000000ull;
            if ((!lastShellNs || seconds >= kShellEvery) && !skip) {
                int32_t shell = kPadShellNone;
                const Error error = readShell(faces, seconds > 86400u ? 86400u : uint32_t(seconds), shell);
                gError = error;
                gRounds = gRounds + 1;
                if (error == kOk) {
                    failedInARow = 0;
                    lastShellNs = now;
                    place = padGearPlace(place, shell);
                    gShellMc = shell;
                } else {
                    gFailed = gFailed + 1;
                    if (++failedInARow >= kGiveUpAfter) { // no old temperature: only the limit of the chip is left
                        skip = 60;
                        place = -1;
                        gShellMc = kPadShellNone;
                        for (auto &face : faces) face = {};
                    }
                }
                gPlace = place;
            }
        }

        int32_t chip = PAD_THERMAL_NONE;
        for (unsigned g = PAD_TG_CPU_D0; g <= PAD_TG_CPUSS; ++g) {
            const int32_t mc = __atomic_load_n(&opd2404_thermal_now[g], __ATOMIC_RELAXED);
            if (mc > chip) chip = mc;
        }
        const int held = int((gMode >> 8) & 0xffu);
        const int used = held >= 1 && held <= 19 ? held + 1 : place;
        const int surfaceLevel = padGearCpuLevel(used);
        __atomic_store_n(&opd2404_stock_gpu_mhz, gMode & 4u ? padGearGpuMHz(used) : 0u, __ATOMIC_RELAXED);
        const uint32_t nits = gMode & 8u ? padGearNits(used) : 0u;
        if (nits != gNits && &opd2404_backlight_set_cap) opd2404_backlight_set_cap(nits * 1000u);
        gNits = nits;
        const int chipLevel = (gMode & 1u) && chip >= kPadJunctionLimitMc ? 0 : -1;
        gLevel = surfaceLevel > chipLevel ? surfaceLevel : chipLevel;
        for (unsigned d = 0; d < kPadCpuDomains; ++d) {
            __atomic_store_n(&opd2404_stock_cap_khz[d],
                             padLowerCap(padCpuLevelKHz(surfaceLevel, d), padCpuLevelKHz(chipLevel, d)), __ATOMIC_RELAXED);
        }
    }
}

int tenths(int32_t mc) { return mc == kPadShellNone ? -999 : mc / 100; }

}  // namespace

extern "C" void opd2404_shell_temp_start(void)
{
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&gStarted, &expected, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    uint32_t mode = 15;
    PE_parse_boot_argn("opd2404-stock-heat", &mode, sizeof(mode));
    gMode = mode;
    for (auto &mc : gSensorMc) mc = kPadShellNone;
    for (auto &mc : gFaceMc) mc = kPadShellNone;
    if (!(mode & 3u)) return;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(shellThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
}

// Temperatures in tenths of a degree, -999 = not read. gear is the tempGear of the stock firmware, level its cpulevel.
extern "C" unsigned opd2404_shell_temp_report(char *out, size_t room)
{
    if (!out || !room) return 0;
    const int n = snprintf(out, room,
        "mode=%u error=%u(sensor %u) owner=%u gpio12=%#x rounds=%u failed=%u\n"
        "skin=%d pa1=%d pa2=%d charge=%d wlan=%d tof=%d front=%d frame=%d back=%d shell=%d\n"
        "gear=%d level=%d cap=%u/%u/%u/%uMHz gpu=%uMHz nits=%u\n",
        gMode, gError, gBadSensor, gOwner, gGpio, gRounds, gFailed,
        tenths(gSensorMc[0]), tenths(gSensorMc[1]), tenths(gSensorMc[2]), tenths(gSensorMc[3]), tenths(gSensorMc[4]),
        tenths(gSensorMc[5]), tenths(gFaceMc[0]), tenths(gFaceMc[1]), tenths(gFaceMc[2]), tenths(gShellMc),
        gPlace < 1 ? -1 : gPlace - 1, gLevel,
        opd2404_stock_cap_khz[0] / 1000, opd2404_stock_cap_khz[1] / 1000, opd2404_stock_cap_khz[2] / 1000,
        opd2404_stock_cap_khz[3] / 1000, opd2404_stock_gpu_mhz, gNits);
    return n > 0 ? (static_cast<size_t>(n) < room ? unsigned(n) : unsigned(room - 1)) : 0;
}
