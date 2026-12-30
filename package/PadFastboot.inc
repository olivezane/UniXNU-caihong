// SPDX-License-Identifier: BSD-2-Clause-Patent
// hw.opd2404_restart_to_fastboot: the next ordinary restart ends in fastboot instead of recovery (package/fastboot-app is the button for it).
// The mark is the one of Linux's "reboot bootloader": pmk8550 SDAM 0x7100 + 0x48, bits 1 to 7, value 2. It is written by the last step of
// the restart, so nothing is left behind when the restart is called off. A panic and a forced restart do not write it.
static constexpr uint32_t kPadFastbootBlock = 0x071u;
static constexpr unsigned kPadFastbootReg = 0x48u;
static constexpr uint8_t kPadFastbootValue = 2u << 1;
static constexpr uint64_t kPadFastbootSeconds = 600u;   // how long a wish for the next restart holds

static volatile uint32_t *padFastbootRead, *padFastbootWrite;
static uint64_t padFastbootUntil;
static uint32_t padFastbootBusy;
static int padFastbootState = -1;                       // 1: ready, otherwise minus the step that failed

static void padPrepareFastboot(void)
{
    auto fail = [](int step) { __atomic_store_n(&padFastbootState, -step, __ATOMIC_RELEASE); IOLog("OPD2404 fastboot: not available, step %d\n", step); };
    auto coreMap = padMapA750Mmio(0x0c400000ULL, 0x3000u);
    auto cnfgMap = padMapA750Mmio(0x0c42d000ULL, 0x4000u);
    if (!coreMap || !cnfgMap) return fail(2);
    const auto *core = reinterpret_cast<const volatile uint32_t *>(coreMap->getVirtualAddress());
    const auto *cnfg = reinterpret_cast<const volatile uint32_t *>(cnfgMap->getVirtualAddress());
    const uint32_t version = core[0], count = core[1] & 0x7ffu;
    if (version < 0x70000000u || version >= 0x80000000u || !count || count > 1024u) return fail(3);
    uint32_t apid = count;
    // Only a channel that belongs to this processor (owner 0) may write.
    for (uint32_t i = 0; i < count && apid == count; ++i) {
        const uint32_t map = core[(0x2000u + 4u * i) / 4u];
        if (map && ((map >> 8) & 0xfffu) == kPadFastbootBlock && !(cnfg[i] & 7u)) apid = i;
    }
    if (apid == count) return fail(4);
    const uint64_t observer = 0x0c440000ULL + 0x20ULL * apid;
    auto readMap = padMapA750Mmio(observer & ~0xfffULL, 0x1000u, true);
    auto writeMap = padMapA750Mmio(0x0c500000ULL + 0x1000ULL * apid, 0x1000u, true);
    if (!readMap || !writeMap) return fail(5);
    auto *read = reinterpret_cast<volatile uint32_t *>(readMap->getVirtualAddress() + (observer & 0xfffULL));
    uint8_t value = 0;
    if (padPowerLogReadPatient(read, kPadFastbootReg, value)) return fail(6);
    padFastbootRead = read;
    padFastbootWrite = reinterpret_cast<volatile uint32_t *>(writeMap->getVirtualAddress());
    (void)readMap.detach();                             // kept until the restart
    (void)writeMap.detach();
    __atomic_store_n(&padFastbootState, 1, __ATOMIC_RELEASE);
    IOLog("OPD2404 fastboot: ready, channel %u, mark %02x\n", apid, value);
}

static int padFastbootWanted(void)
{
    const int state = __atomic_load_n(&padFastbootState, __ATOMIC_ACQUIRE);
    return state != 1 ? state : mach_absolute_time() < __atomic_load_n(&padFastbootUntil, __ATOMIC_ACQUIRE);
}

// For the sysctl, which may sleep: a preparation that failed during the start is tried again each time somebody asks.
extern "C" int opd2404_fastboot_get(void)
{
    if (__atomic_load_n(&padFastbootState, __ATOMIC_ACQUIRE) < -1 && !__atomic_exchange_n(&padFastbootBusy, 1u, __ATOMIC_ACQUIRE)) {
        if (__atomic_load_n(&padFastbootState, __ATOMIC_ACQUIRE) != 1) padPrepareFastboot();
        __atomic_store_n(&padFastbootBusy, 0u, __ATOMIC_RELEASE);
    }
    return padFastbootWanted();
}

extern "C" int opd2404_fastboot_set(int on)
{
    if (__atomic_load_n(&padFastbootState, __ATOMIC_ACQUIRE) != 1) return -1;
    uint64_t wait = 0;
    nanoseconds_to_absolutetime(kPadFastbootSeconds * 1000000000ULL, &wait);
    __atomic_store_n(&padFastbootUntil, on ? mach_absolute_time() + wait : 0ULL, __ATOMIC_RELEASE);
    return 0;
}

// The last step of a restart, after the file systems are closed. A refused write only means that the tablet restarts as it always did.
extern "C" void opd2404_fastboot_mark(void)
{
    if (padFastbootWanted() != 1) return;
    for (unsigned again = 0; again < 3; ++again) {
        uint8_t value = 0;
        if (padPowerLogRead(padFastbootRead, kPadFastbootReg, value)) continue;
        if ((value & 0xfeu) == kPadFastbootValue) return;
        padFastbootWrite[4] = (value & 1u) | kPadFastbootValue;
        __asm__ volatile("dsb sy" ::: "memory");
        padFastbootWrite[0] = kPadFastbootReg << 4;     // one byte
        __asm__ volatile("dsb sy" ::: "memory");
        (void)padPmicSpmiWait(padFastbootWrite);
    }
}
