#!/usr/bin/env python3
"""The touch service loop of package/PadTouchGpio.inc when loading the firmware fails again and again: the real loop."""
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
CASES = ("wake", "wake10", "fault", "always", "off", "turn", "turnoff", "lost")
# Changes that undo one part, and a case that must see each.
MUTATIONS = (
    ("gives up after three", "if (retry.due(mach_absolute_time())) {", "if (retry.failures < 3 && retry.due(mach_absolute_time())) {", "wake10"),
    ("waits for an interrupt", "                    retry.failed(mach_absolute_time());\n", "", "fault"),
    ("loads while the screen is off", "                retry.asleep();\n", "", "off"),
    ("grip zones do not follow", "if (!asleep && !consecutiveWdt && padTouchFollowPicture(chip)) {", "if (false) {", "turn"),
    ("grip command to a sleeping chip", "if (!asleep && !consecutiveWdt && padTouchFollowPicture(chip)) {", "if (padTouchFollowPicture(chip)) {", "turnoff"),
    ("a lost grip command after a load", "    padTouchGripAngle = -1;  ", "    ", "lost"),
    ("no pause", "                    retry.count(mach_absolute_time());\n", "", "wake10"),
)


class TouchRetry(unittest.TestCase):
    def build(self, stage, mutation=None):
        text = (DEVICE / "package/PadTouchGpio.inc").read_text()
        if mutation:
            assert text.count(mutation[0]) == 1, mutation
            text = text.replace(*mutation)
        start = text.index("    unsigned consecutiveWdt = 0, serviced = 0;")
        end = text.index("    opd2404_digitizer_reset();\n    __atomic_store_n(&padTouchBusState, 5u", start)
        (stage / "loop.inc").write_text(text[start:end])
        (stage / "grip.inc").write_text(text[text.index("static int padTouchGripAngle;"):text.index("static void padRunTouchWire(")])
        subprocess.run(["clang++", "-std=gnu++20", "-w", "-g", "-O1", "-fsanitize=address,undefined", f"-I{stage}", f"-I{DEVICE / 'package'}",
                        DEVICE / "tests/pad_touch_retry.cpp", "-o", stage / "retry"], check=True)
        return stage / "retry"

    def test_cases(self):
        with tempfile.TemporaryDirectory() as directory:
            program = self.build(Path(directory))
            for case in CASES:
                with self.subTest(case):
                    run = subprocess.run([program, case], capture_output=True, text=True, timeout=60)
                    print(run.stdout, end="")
                    self.assertEqual(run.returncode, 0, run.stderr[-1500:])

    def test_mutations(self):
        for what, old, new, case in MUTATIONS:
            with self.subTest(what), tempfile.TemporaryDirectory() as directory:
                self.assertNotEqual(subprocess.run([self.build(Path(directory), (old, new)), case], capture_output=True, timeout=60).returncode, 0)


if __name__ == "__main__":
    unittest.main()
