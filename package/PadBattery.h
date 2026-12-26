// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The first eight fields must all come from the same complete poll.
enum PadBatteryField { Online, Status, Present, Capacity, Voltage, Current, Charge, Temperature,
                       UsbVoltage, UsbCurrent, UsbLimit, Full, UsbMax, ChargerEnabled, Health, ChargeType,
                       AdapterType, DesignCapacity, UsbVoltageMax, AdapterSubtype, VbusCollapse,
                       BatteryVoltageMax, TypecCcOrientation, CidStatus, TypecMode, CycleCount, FieldCount };
struct PadBatteryReading {
    uint32_t valid;
    int32_t value[FieldCount];
};

// OPD2404 17.0.0.101 oplus_chg_v2.ko, oem_read_buffer (0x21f0dc). The stock
// gauge uses function 0x198 in live.dts oplus,gauge_groups for its raw CC.
namespace PadBatteryGauge {
constexpr uint32_t request[] = {0x800a, 1, 0x10000, 0x200};

// battery_chg_callback (0x21573c, 0x215774) copies the data at +12 to +0x1d54.
// oplus_sm8350_get_batt_cc (0x221c3c) reads +0x1d70. The separate UI count
// and charger cycle are different fields. Use copies for unaligned messages.
// The neighbours show that the place is right (left is in 0.01 mAh on this tablet): the same stock functions take mAh left at +0x1d64 (get_batt_rm), the charger's
// cycle at +0x1d68 (get_charger_cycle), full mAh at +0x1d6c (get_batt_fcc) and health in % at +0x1d74 (get_batt_soh).
struct Neighbours { int32_t left, chargerCycle, full, cycles, health; };
inline bool decode(const uint8_t *data, uint32_t bytes, PadBatteryReading &reading, Neighbours &near)
{
    constexpr unsigned prefix = 12, capacity = request[3], offset = 0x1d70 - 0x1d54;
    if (bytes != prefix + capacity + 4 || __builtin_memcmp(data, request, prefix)) return false;
    uint32_t length;
    __builtin_memcpy(&length, data + prefix + capacity, sizeof(length));
    if (length < offset + 8 || length > capacity) return false;
    int32_t cycles;
    __builtin_memcpy(&cycles, data + prefix + offset, sizeof(cycles));
    if (cycles < 0) return false;
    __builtin_memcpy(&near, data + prefix + 0x1d64 - 0x1d54, sizeof(near));
    reading.value[CycleCount] = cycles;
    reading.valid |= 1u << CycleCount;
    return true;
}
}

struct PadChargerState {
    uint32_t fastchgEnabled;
    uint32_t thermalSuspended;
    uint32_t pdRequestedMv;
    uint32_t qcRequestedMv;
    uint32_t targetIclUa;
    uint32_t appliedIclUa;
    uint32_t targetFccUa;
    uint32_t appliedFccUa;
    uint32_t appliedFvMv;
    uint32_t collapseCeilingUa;
    uint32_t cmdSent;
    uint32_t cmdOk;
    uint32_t cmdErr;
    uint32_t cmdTimeout;
    uint32_t lastSetOp;
    uint32_t lastSetId;
    uint32_t lastSetVal;
    int32_t lastSetRc;
    uint8_t qcDetectSent;
    uint8_t hvStage; // 0=idle, 1=drop_icl_500, 2=wait_9v, 3=active_9v, 4=fallback_5v
    uint8_t mode; // 0=battery, 1=sdp, 2=cdp, 3=dcp, 4=typec, 5=pd5v, 6=pd9v, 7=qc5v, 8=qc9v
};
extern "C" bool opd2404_battery_update(const PadBatteryReading *);
extern "C" bool opd2404_charger_state(PadChargerState *);
void opd2404_smc_update(const PadBatteryReading &);
void opd2404_smc_publish();
