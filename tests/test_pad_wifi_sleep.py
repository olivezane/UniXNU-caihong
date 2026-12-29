#!/usr/bin/env python3
"""Wi-Fi around a sleep: opd2404_wifi_sleep as the AirDrop build compiles it, and the gate of the deepest standby of package/PadSleep.cpp."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(DEVICE / "scripts"))
FLAGS = ["clang++", "-std=gnu++20", "-w", "-g", "-O1", "-fsanitize=address,undefined"]
# Undo one part each; the sequence with the chip in M3 must notice.
MUTATIONS = (
    ("no wait for the teardown", "for (; ms < 2000 && nw_wifi_teardown_pending(); ms += 10) { sheng_wifi_wake(); IOSleep(10); }", ""),
    ("the radio before the chip is awake", "nw_wifi_m3_request(0);", ""),
    ("no wait for the radio", "if (st.state != NW_STA_OFF) break;", "break;"),
    ("the chip before its link", "if (link < 0) return;", ""),
    ("a second message counts", "if (gSleepRadioOff || !gPower || restarting) return;", "if (!gPower || restarting) return;"),
)
GATE = """
#include <cstdint>
#include <cstdio>
static unsigned gDeepSleepMode; static uint32_t gDeepRefused, gDeepRefusedWifi; static int link, ufs, parked;
extern "C" bool opd2404_wifi_link_powered(void) { return link; }
extern "C" bool opd2404_ufs_park(void) { ++parked; return ufs; }
%s
int main() {
    int bad = 0;
    for (gDeepSleepMode = 0; gDeepSleepMode < 4; ++gDeepSleepMode) for (link = 0; link < 2; ++link) for (ufs = 0; ufs < 2; ++ufs) {
        parked = 0; gDeepRefused = gDeepRefusedWifi = 0;
        const bool ready = opd2404_deep_sleep_ready();
        const bool want = gDeepSleepMode == 2 || (gDeepSleepMode == 1 && !link && ufs);
        // Storage is parked only when nothing else forbids the standby: nobody would unpark it.
        bad += ready != want || parked != (gDeepSleepMode == 1 && !link) || gDeepRefused != !want || gDeepRefusedWifi != (gDeepSleepMode == 1 && link);
    }
    printf("gate: %%d wrong of 16\\n", bad);
    return bad;
}
"""


class WifiSleep(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        os.environ["UNIXNU_PAD_AWDL"] = "1"
        import compose_pad_wifi
        compose_pad_wifi.AWDL = True
        text = compose_pad_wifi.network_source(DEVICE, "WifiNet.cpp")
        start = text.index("static bool gSleepRadioOff, gSleepM3, gSleepLink;")
        cls.source = text[start:text.index('extern "C" void opd2404_wifi_notify_link_lost(int reason) {', start)]

    def program(self, stage, source):
        (stage / "sleep.inc").write_text(source)
        subprocess.run([*FLAGS, f"-I{stage}", DEVICE / "tests/pad_wifi_sleep.cpp", "-o", stage / "sleep"], check=True)
        return stage / "sleep"

    def test_order_and_failures(self):
        with tempfile.TemporaryDirectory() as directory:
            program = self.program(Path(directory), self.source)
            for mode in "01234":
                with self.subTest(mode=mode):
                    run = subprocess.run([program, mode], capture_output=True, text=True, timeout=60)
                    print(run.stdout, end="")
                    self.assertEqual(run.returncode, 0, run.stderr[-1500:])

    def test_mutations_are_noticed(self):
        for name, old, new in MUTATIONS:
            with self.subTest(name), tempfile.TemporaryDirectory() as directory:
                self.assertEqual(self.source.count(old), 1)
                program = self.program(Path(directory), self.source.replace(old, new))
                self.assertNotEqual(subprocess.run([program, "3"], capture_output=True, timeout=60).returncode, 0)

    def test_deepest_standby_gate(self):
        text = (DEVICE / "package/PadSleep.cpp").read_text()
        start = text.index('extern "C" bool opd2404_deep_sleep_ready(void)\n{')
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "gate.cpp").write_text(GATE % text[start:text.index("\n}\n", start) + 3])
            subprocess.run([*FLAGS, stage / "gate.cpp", "-o", stage / "gate"], check=True)
            subprocess.run([stage / "gate"], check=True)


if __name__ == "__main__":
    unittest.main()
