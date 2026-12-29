// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run by tests/test_pad_backlight.py, which cuts the real code of package/PadBacklight.cpp into driver.inc. Simulates both KTZ8866 chips.
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
struct IOLock {};
static IOLock theLock;
static int locked;
static IOLock *IOLockAlloc() { return &theLock; }
static void IOLockFree(IOLock *) {}
static void IOLockLock(IOLock *) { assert(!locked++); }
static void IOLockUnlock(IOLock *) { assert(!--locked); }
static void IOSleep(unsigned) {}
static void IODelay(unsigned) {}
enum { GENI_FW_REVISION = 0x68, GENI_IF_DISABLE = 0x64, GENI_CLK_CFG = 0x48, GENI_SCL_COUNTERS = 0x278, GENI_DMA_MODE = 0x258,
       GENI_TX_FIFO_STATUS = 0x800, GENI_RX_FIFO_STATUS = 0x804, GENI_PROTO_I2C = 3 };
#define GENI_TX_FIFO_WORDS(v) (v)
#define GENI_RX_FIFO_WORDS(v) (v)
struct Map { uint64_t base; uint64_t getVirtualAddress() const { return base; } };
template <class T> struct OSSharedPtr { T value{}; bool there = false; explicit operator bool() const { return there; } bool operator!() const { return !there; } const T *operator->() const { return &value; } };
using IOMemoryMap = Map;
static OSSharedPtr<IOMemoryMap> mapRegisters(uint64_t address, size_t, bool = false) { return {{address}, true}; }
static uint32_t votes = 0xfu << 18;
static uint32_t reg(const OSSharedPtr<IOMemoryMap> &map, unsigned offset)
{
    if (map->base == 0x152000) return votes;
    if (map->base == 0x123000 || map->base == 0x118000) return 0;
    if (map->base >= 0xf000000) return 4;
    return offset == GENI_FW_REVISION ? GENI_PROTO_I2C << 8 : offset == GENI_CLK_CFG || offset == GENI_SCL_COUNTERS ? 1 : 0;
}
static void vote(const OSSharedPtr<IOMemoryMap> &, uint32_t bits, bool on) { votes = on ? votes | bits : votes & ~bits; }
struct Bus { volatile uint32_t *base; uint32_t failure, irq; };
static bool prepareBus(Bus &) { return true; }
static void releaseBus(Bus &) {}
static uint8_t chip[2][256];
static unsigned wentDark;
static bool lit() { return chip[0][8] && (chip[0][4] | chip[0][5]); }
static bool transfer(Bus &bus, uint8_t r, uint8_t &value, bool write)
{
    uint8_t *c = chip[reinterpret_cast<uintptr_t>(bus.base) == 0xa98000 ? 0 : 1];
    const bool was = lit();
    if (write) c[r] = value; else value = c[r];
    if (was && !lit()) ++wentDark;
    return true;
}
#include "PadBacklightMap.inc"
extern "C" volatile int32_t opd2404_backlight_service_stats[8];
volatile int32_t opd2404_backlight_service_stats[8];
#include "driver.inc"

static unsigned light(unsigned i = 0) { return chip[i][8] ? unsigned(chip[i][5]) << 3 | chip[i][4] : 0; }
static int level() { int32_t v = -1; assert(!opd2404_backlight_get_level(&v)); return v; }
int main()
{
    for (auto &c : chip) { c[4] = kKtz8866BacklightMap[912] & 7; c[5] = kKtz8866BacklightMap[912] >> 3; c[8] = 0x4f; }
    assert(level() == 912);
    const unsigned lowest = kKtz8866BacklightMap[2], normal = kKtz8866BacklightMap[600];
    // The slider down to 0 and up again: never dark, and never below the lowest level.
    for (int v = 600; v >= 0; --v) {
        assert(!opd2404_backlight_set_level(unsigned(v)) && !wentDark);
        assert(light() == kKtz8866BacklightMap[v < 2 ? 2 : v] && light(1) == light() && level() == (v < 2 ? 2 : v));
    }
    assert(!opd2404_backlight_set_level(3) && light() == kKtz8866BacklightMap[3]);
    // macOS sends 0 and turns the display off; the next wake has the light of before.
    assert(!opd2404_backlight_set_level(600) && light() == normal);
    assert(!opd2404_backlight_set_level(0) && light() == lowest);
    assert(opd2404_backlight_power(false) && !light() && !light(1));
    // While the display is off no request lights it.
    assert(!opd2404_backlight_set_level(0) && !light());
    assert(opd2404_backlight_power(true) && light() == normal && light(1) == normal);
    assert(opd2404_backlight_power(false) && !opd2404_backlight_set_level(900) && !light());
    assert(opd2404_backlight_power(true) && light() == kKtz8866BacklightMap[900]);
    assert(!opd2404_backlight_set_level(5000) && light() == kKtz8866BacklightMap[2047]);
    assert(votes == 0xfu << 18 && !locked);
}
