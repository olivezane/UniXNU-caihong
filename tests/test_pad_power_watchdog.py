"""The watchdog of the power chip (package/PadUfsBootTrace.inc): an answer that comes while the thread is off its core counts, and a
set-up that could not be verified is still refreshed. The functions are taken from the source and run against a made-up bus."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

SOURCE = (Path(__file__).resolve().parents[1] / "package/PadUfsBootTrace.inc").read_text()


def function(name):
    start = SOURCE.index(re.search(r"^static \w+ " + name + r"\(", SOURCE, re.M)[0])
    return SOURCE[start:SOURCE.index("\n}\n", start) + 3]


MOCK = r"""
#include <cassert>
#include <cstdint>
static uint64_t now = 1, jump;                  // jump: the thread loses this time after its first look at the bus
static volatile uint32_t bus[8];
static uint32_t answer; static int writes; static bool silent;
namespace PadGunyahWatchdog {
static uint64_t frequency() { return 19200000; }
static uint64_t counter() { static int calls; now += 10; if (jump && ++calls % 2 == 0) { now += jump; if (!silent) bus[2] = answer; } return now; }
}
static volatile uint32_t gPmicWdtLate, gPmicWdtPets, gPmicWdtErrors; static volatile int32_t gPmicWdtStage; static unsigned gPmicWdtFault;
static constexpr uint8_t kPmicRegWdPet = 0x50;
static bool padPmicSpmiAcquire(bool) { return true; }
static void padPmicSpmiRelease() {}
static bool padPmicSpmiWrite8Raw(uint8_t reg, uint8_t value) { assert(reg == 0x50 && value == 1); ++writes; return true; }
"""
MAIN = r"""
int main()
{
    answer = 1; jump = 19200000 / 100; bus[2] = 0;                      // 10 ms off the core, the answer is there
    assert(padPmicSpmiWait(bus) && gPmicWdtLate == 1);
    answer = 3; bus[2] = 0; assert(!padPmicSpmiWait(bus));               // an answer that says "failed"
    silent = true; bus[2] = 0; assert(!padPmicSpmiWait(bus));            // no answer at all
    gPmicWdtStage = 1; assert(padPmicWdtPet() && writes == 1);
    gPmicWdtStage = -9; assert(padPmicWdtPet() && writes == 2);          // it may be running: refresh it
    gPmicWdtStage = -4; assert(!padPmicWdtPet() && writes == 2);         // no channel of ours
    gPmicWdtStage = -9; gPmicWdtFault = 2; assert(!padPmicWdtPet() && writes == 2);    // the test of the old behaviour
}
"""


class PowerWatchdog(unittest.TestCase):
    def test_late_answer_and_unverified_setup(self):
        body = "".join(function(n) for n in ("padPmicSpmiWait", "padPmicWdtUsable", "padPmicWdtPet"))
        body = re.sub(r"__asm__ volatile\([^;]*\);", ";", body)
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "test.cpp"
            source.write_text(MOCK + body + MAIN)
            subprocess.run(["c++", "-std=c++20", "-Wall", "-Wno-volatile", "-Wno-deprecated-volatile", "-o", folder + "/test", source], check=True)
            subprocess.run([folder + "/test"], check=True)

    def test_failed_setup_is_repeated_and_refreshed(self):
        setup = function("padPmicWdtInit")
        self.assertIn("gPmicWdtTries < 3u", setup)
        # Only the test modes, which reprogram the timer, may insist on a verified set-up.
        rest = SOURCE[SOURCE.index("static bool padPmicWdtPet()"):]
        self.assertEqual(len(re.findall(r"gPmicWdtStage, __ATOMIC_ACQUIRE\) [!=]= 1", rest)), 2)


if __name__ == "__main__":
    unittest.main()
