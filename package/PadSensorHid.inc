// SPDX-License-Identifier: BSD-2-Clause-Patent
// Native macOS IOHIDEventService thermal & power sensors backed by real SM8650
// TSENS (opd2404_thermal_now) and PM8550 PMIC GLINK (opd2404_battery_power_sample).
// Exposes standard Apple Silicon HID sensor usage pages:
//   - 0xFF00 / 0x0005 (Temperature, kIOHIDEventTypeTemperature = 15): SOC MTR Temp Sensor, GPU MTR Temp Sensor
//   - 0xFF08 / 0x0003 (Voltage,     kIOHIDEventTypePower       = 25): OPD2404 Battery Voltage
//   - 0xFF08 / 0x0002 (Current,     kIOHIDEventTypePower       = 25): OPD2404 Battery Current
//   - 0x0020 / 0x008A (Orientation, kIOHIDEventTypeOrientation = 10): how the tablet is held, only while hw.opd2404_rotate was switched on
#include "PadHidEventServiceAbi.h"
#include "PadOrient.h"
#include "PadThermal.h"

extern "C" {
extern volatile int32_t opd2404_thermal_now[PAD_THERMAL_GROUPS] __attribute__((weak_import));
void opd2404_thermal_sample(void) __attribute__((weak_import));
void opd2404_battery_power_sample(int32_t *outVoltageUv, int32_t *outCurrentUa) __attribute__((weak_import));
}

enum PadSensorKind : uint8_t {
    kPadSensorSocTemp = 0,
    kPadSensorGpuTemp = 1,
    kPadSensorBattVolt = 2,
    kPadSensorBattCurr = 3,
    kPadSensorCount = 4,
    kPadSensorOrient = 5,    // not among those that always start
};

static int padOrientAngle;      // what the orientation service answers

class PadSensorHid : public IOHIDEventService {
    OSDeclareDefaultStructors(PadSensorHid)
    PadSensorKind kind = kPadSensorSocTemp;
    uint32_t usagePage = 0xff00u;
    uint32_t usage = 5u;
    const char *productName = "SOC MTR Temp Sensor";
public:
    bool configure(PadSensorKind k, uint32_t page, uint32_t u, const char *name) {
        kind = k;
        usagePage = page;
        usage = u;
        productName = name;
        return true;
    }

    bool handleStart(IOService *provider) override {
        (void)provider;
        setProperty("Built-In", true);
        setProperty("PrimaryUsagePage", usagePage, 32u);
        setProperty("PrimaryUsage", usage, 32u);
        setProperty("Product", productName);
        setProperty("Transport", "SoC");
        return true;
    }

    OSString *getTransport() override { return OSDynamicCast(OSString, getProperty("Transport")); }
    OSString *getProduct() override { return OSDynamicCast(OSString, getProperty("Product")); }
    UInt32 getPrimaryUsagePage() override { return usagePage; }
    UInt32 getPrimaryUsage() override { return usage; }

    IOHIDEvent *copyEvent(IOHIDEventType type, IOHIDEvent *matching, IOOptionBits options) override {
        (void)matching;
        (void)options;
        const uint64_t ts = mach_absolute_time();
        if (type == 15u /* kIOHIDEventTypeTemperature */ &&
            (kind == kPadSensorSocTemp || kind == kPadSensorGpuTemp)) {
            if (opd2404_thermal_sample) opd2404_thermal_sample();
            int32_t tempMc = 38000;
            if (&opd2404_thermal_now) {
                if (kind == kPadSensorGpuTemp) {
                    const int32_t t = __atomic_load_n(&opd2404_thermal_now[PAD_TG_GPU], __ATOMIC_RELAXED);
                    if (t > -40000 && t < 150000) tempMc = t;
                } else {
                    int32_t best = PAD_THERMAL_NONE;
                    for (unsigned g = 0; g <= PAD_TG_CPUSS; ++g) {
                        const int32_t t = __atomic_load_n(&opd2404_thermal_now[g], __ATOMIC_RELAXED);
                        if (t > -40000 && t < 150000 && t > best) best = t;
                    }
                    if (best > -40000) tempMc = best;
                }
            }
            const IOFixed fixedC = static_cast<IOFixed>((static_cast<int64_t>(tempMc) * 65536LL) / 1000LL);
            return IOHIDEvent::temperatureEvent(ts, fixedC, 0u);
        }
        if (type == 25u /* kIOHIDEventTypePower */ &&
            (kind == kPadSensorBattVolt || kind == kPadSensorBattCurr)) {
            int32_t uv = 0, ua = 0;
            if (opd2404_battery_power_sample) opd2404_battery_power_sample(&uv, &ua);
            if (uv <= 1000000 || uv >= 20000000) return nullptr;    // no reading yet: say nothing instead of a made-up value
            if (kind == kPadSensorBattVolt) {
                const int64_t mv = uv / 1000;
                const int64_t fixedV = (mv * 65536LL) / 1000LL;
                return IOHIDEvent::powerEvent(ts, fixedV, 2u /* Voltage */, 0u, 0u);
            } else {
                const int64_t absUa = ua < 0 ? -static_cast<int64_t>(ua) : static_cast<int64_t>(ua);
                if (absUa >= 20000000) return nullptr;
                const int64_t ma = absUa / 1000;
                const int64_t fixedA = (ma * 65536LL) / 1000LL;
                return IOHIDEvent::powerEvent(ts, fixedA, 1u /* Current */, 0u, 0u);
            }
        }
        if (type == 10u && kind == kPadSensorOrient) return orientation(ts);
        return IOHIDEventService::copyEvent(type, matching, options);
    }

    static IOHIDEvent *orientation(uint64_t ts) {
        IOHIDEvent *event = IOHIDEvent::orientationEvent(ts, 2u /* tilt */, 0u);
        if (event) event->setFixedValue(0xa0006u /* tilt about Z */,
                                        padOrientTilt(__atomic_load_n(&padOrientAngle, __ATOMIC_ACQUIRE)) * 65536, 0u);
        return event;
    }
};
OSDefineMetaClassAndStructors(PadSensorHid, IOHIDEventService)

static PadSensorHid *padSensorHids[kPadSensorCount];
static IOService *padSensorProvider;

extern "C" void opd2404_sensor_hid_start(IOService *provider)
{
    if (!provider) return;
    if (__atomic_load_n(&padSensorHids[0], __ATOMIC_ACQUIRE)) return;
    provider->retain();
    __atomic_store_n(&padSensorProvider, provider, __ATOMIC_RELEASE);
    struct Spec { PadSensorKind k; uint32_t page; uint32_t usage; const char *name; };
    static const Spec specs[kPadSensorCount] = {
        {kPadSensorSocTemp,  0xff00u, 5u, "SOC MTR Temp Sensor"},
        {kPadSensorGpuTemp,  0xff00u, 5u, "GPU MTR Temp Sensor"},
        {kPadSensorBattVolt, 0xff08u, 3u, "OPD2404 Battery Voltage"},
        {kPadSensorBattCurr, 0xff08u, 2u, "OPD2404 Battery Current"},
    };
    for (unsigned i = 0; i < kPadSensorCount; ++i) {
        auto *s = new PadSensorHid;
        if (!s) continue;
        s->configure(specs[i].k, specs[i].page, specs[i].usage, specs[i].name);
        const bool attached = s->init() && s->attach(provider);
        if (attached && s->start(provider)) {
            __atomic_store_n(&padSensorHids[i], s, __ATOMIC_RELEASE);
        } else {
            if (attached) s->detach(provider);
            s->release();
        }
    }
}

// The angle of the picture for WindowServer. Only the thread of PadSensors.cpp calls this. The service appears with the first call: a sensor
// that is there from the start and says 0 would take back an angle chosen in the display settings. False: not yet, try again.
extern "C" bool opd2404_orientation_hid_publish(int angle)
{
    static PadSensorHid *service;
    __atomic_store_n(&padOrientAngle, angle, __ATOMIC_RELEASE);
    if (service) {
        IOHIDEvent *event = PadSensorHid::orientation(mach_absolute_time());
        if (!event) return false;
        service->dispatchEvent(event);
        event->release();
        return true;
    }
    IOService *provider = __atomic_load_n(&padSensorProvider, __ATOMIC_ACQUIRE);
    char uuid[37]{};
    // SkyLight and QuartzCore look for the display whose DisplayContainerID is this (build_pad_display.py).
    if (!provider || !opd2404_builtin_display_uuid(uuid)) return false;
    auto *fresh = new PadSensorHid;
    if (!fresh) return false;
    fresh->configure(kPadSensorOrient, 0x20u, 0x8au, "OPD2404 Orientation");
    const bool attached = fresh->init() && fresh->setProperty("kUSBContainerID", uuid) && fresh->attach(provider);
    if (attached && fresh->start(provider)) {
        service = fresh;        // whoever finds it asks for the present angle (copyEvent)
        return true;
    }
    if (attached) fresh->detach(provider);
    fresh->release();
    return false;
}
