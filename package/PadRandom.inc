// SPDX-License-Identifier: BSD-2-Clause-Patent
// hw.opd2404_random: gives the kernel's random numbers a new start from the chip's generator. The seed in the image (/chosen/random-seed) is
// the same at every start, and prngseedd, which adds to it on a Mac, needs a Secure Enclave. write_random only mixes in: it cannot make
// the numbers worse. The text never holds a number that was read. Off with opd2404-random=0.
#include "PadRandom.h"
extern "C" int write_random(void *, u_int);
static char padRandomText[96] = "pending\n";

static void padFeedRandom(void)
{
    int on = 1;
    PE_parse_boot_argn("opd2404-random", &on, sizeof(on));
    if (!on) { strlcpy(padRandomText, "off\n", sizeof(padRandomText)); return; }
    auto map = padMapA750Mmio(0x010c3000ULL, 0x1000u);
    if (!map) { strlcpy(padRandomText, "no mapping\n", sizeof(padRandomText)); return; }
    const auto *regs = reinterpret_cast<const volatile uint32_t *>(map->getVirtualAddress());
    uint32_t seed[16];
    unsigned fed = 0;
    PadRandomResult result = PadRandomGood;
    for (; fed < 4; ++fed) {
        result = padRandomFill(seed, 16, [&](unsigned at) { return regs[at / 4u]; }, [] { IODelay(10); });
        if (result != PadRandomGood) break;
        write_random(seed, sizeof(seed));
    }
    memset_s(seed, sizeof(seed), 0, sizeof(seed));
    snprintf(padRandomText, sizeof(padRandomText), "fed=%u bytes result=%s\n", fed * unsigned(sizeof(seed)),
             result == PadRandomGood ? "good" : result == PadRandomStuck ? "stuck" : "no answer");
    IOLog("OPD2404 random: %s", padRandomText);
}
extern "C" const char *opd2404_random_text(void) { return padRandomText; }
