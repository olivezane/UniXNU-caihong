#!/usr/bin/env python3
"""The picture that turns with the tablet: package/PadOrient.h and the real orientTick() of package/PadSensors.cpp."""
import json
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
MUTATIONS = (
    ("PadOrient.h", "turns the wrong way", "return y > 0 ? 90 : 270;", "return y > 0 ? 270 : 90;"),
    ("PadOrient.h", "tilt the wrong way", "(360 - angle) % 360", "angle"),
    ("PadOrient.h", "turns at once", "ms - s.wantedMs >= kPadOrientSettleMs", "true"),
    ("PadOrient.h", "one sample after a pause", " || ms - s.lastMs > kPadOrientGapMs", ""),
    ("PadOrient.h", "flat", "az > kPadOrientFlat || ", ""),
    ("PadSensors.cpp", "sensor without the switch", "if ((!on && !gOrientStarted) || ", "if ("),
    ("PadSensors.cpp", "turns while the display is off", "    if (opd2404_gop_asleep && opd2404_gop_asleep()) return;", ""),
    ("PadSensors.cpp", "turns with the keyboard on", " || (opd2404_cover_wired && opd2404_cover_wired())", ""),
    ("PadSensors.cpp", "a refusal counts as told", "if (!opd2404_orientation_hid_publish(gOrient.shown)) return;", "opd2404_orientation_hid_publish(gOrient.shown);"),
)


class Orient(unittest.TestCase):
    def run_with(self, mutation=None):
        texts = {name: (DEVICE / "package" / name).read_text() for name in ("PadOrient.h", "PadSensors.cpp")}
        if mutation:
            name, _, old, new = mutation
            assert texts[name].count(old) == 1, mutation
            texts[name] = texts[name].replace(old, new)
        text = texts["PadSensors.cpp"]
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "PadOrient.h").write_text(texts["PadOrient.h"])
            (stage / "orient.inc").write_text(text[text.index("volatile int32_t gRotate"):text.index("void decodeStdSensorEvent(")])
            subprocess.run(["clang++", "-std=c++20", "-Wall", "-Wno-unknown-pragmas", "-Wno-pointer-bool-conversion", "-g", "-fsanitize=address,undefined",
                            f"-I{stage}", DEVICE / "tests/pad_orient.cpp", "-o", stage / "run"], check=True)
            return subprocess.run([stage / "run"], capture_output=True, text=True)

    def test_turning(self):
        run = self.run_with()
        self.assertEqual(run.returncode, 0, run.stderr[-1500:])

    def test_mutations(self):
        for mutation in MUTATIONS:
            with self.subTest(mutation[1]):
                self.assertNotEqual(self.run_with(mutation).returncode, 0)

    def test_stock_values(self):
        """The speakers and the panel as the stock firmware has them; skipped without the extracted files."""
        stock = DEVICE / ".cache/stock-17.0.0.101"
        manager = stock / "odm/etc/resourcemanager.xml"
        if not manager.exists():
            self.skipTest("stock firmware not extracted")
        cmds = dict(re.findall(r'fold_state="0" rotation="(\d+)" cmds="(0x\d+)"', manager.read_text()))
        self.assertEqual(cmds, {"0": "0x00", "90": "0x00", "180": "0x02", "270": "0x02"})

    def test_kernel_function(self):
        """orientationEvent by its name in the kernel's symbols; skipped without the kernelcache."""
        for build, folder in (("26C91", "abi-26C91/"), ("26C62", "abi-26C62/")):
            kernel = DEVICE / f"out/build/ipsw/{build}/kernelcache.decompressed"
            if not kernel.exists():
                self.skipTest("no kernelcache")
            fixture = json.loads((DEVICE / f"scripts/{folder}hid-event-service-{build}.json").read_text())
            script = ("import sys;from pathlib import Path;sys.path.insert(0,'sources/UniXNU/kits/XnuPrelink');from kc_image import Image\n"
                      "raw=Path(sys.argv[1]).read_bytes();img=Image(raw)\n"
                      "for va,off in img.entries.values():\n"
                      "  for a,n in Image(raw,off).symbols().items():\n"
                      "    if sys.argv[2] in (n if isinstance(n,list) else [n]): print(hex(a))\n")
            name = "__ZN10IOHIDEvent16orientationEventEyjj"
            found = subprocess.run(["python3", "-c", script, kernel, name], cwd=DEVICE, capture_output=True, text=True, check=True).stdout.split()
            self.assertEqual(found, [fixture["bindings"][name]])


if __name__ == "__main__":
    unittest.main()
