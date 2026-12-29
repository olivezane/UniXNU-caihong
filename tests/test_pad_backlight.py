#!/usr/bin/env python3
"""The lowest brightness of package/PadBacklight.cpp: the real driver code against two simulated backlight chips."""
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
MUTATIONS = (
    ("no lowest level", "constexpr uint32_t kMinLevel = 2u;", "constexpr uint32_t kMinLevel = 0u;"),
    ("a wake as dark as the last request", "if (clamped > 0) {\n                        awake", "if (shown > 0) {\n                        awake"),
    ("light while the display is off", "if (!panelOff) {", "if (true) {"),
)


class Backlight(unittest.TestCase):
    def run_with(self, mutation=None):
        text = (DEVICE / "package/PadBacklight.cpp").read_text()
        if mutation:
            assert text.count(mutation[0]) == 1, mutation
            text = text.replace(*mutation)
        state = text[text.index("struct Engine {"):text.index("OSSharedPtr<IOMemoryMap> mapRegisters(")]
        driver = text[text.index("constexpr uint8_t brightnessRegs[]"):text.index('extern "C" int opd2404_backlight_step(')]
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "driver.inc").write_text("namespace {\n" + state + driver)
            subprocess.run(["clang++", "-std=c++17", "-w", "-g", "-fsanitize=address,undefined", f"-I{stage}", f"-I{DEVICE / 'package'}",
                            DEVICE / "tests/pad_backlight_floor.cpp", "-o", stage / "run"], check=True)
            return subprocess.run([stage / "run"], capture_output=True, text=True)

    def test_floor(self):
        run = self.run_with()
        self.assertEqual(run.returncode, 0, run.stderr[-1500:])

    def test_mutations(self):
        for what, old, new in MUTATIONS:
            with self.subTest(what):
                self.assertNotEqual(self.run_with((old, new)).returncode, 0)

    def run_service(self, mutation=None):
        text = (DEVICE / "package/PadBacklightService.cpp").read_text()
        body = text[text.index("    void applyHardwareLevel(uint32_t next) {"):text.index("    static void requestFired(")]
        if mutation:
            assert body.count(mutation[0]) == 1, mutation
            body = body.replace(*mutation)
        numbers = "".join(line + "\n" for line in text.split("\n") if line.startswith(("constexpr uint32_t kRetries", "constexpr uint32_t kStepMs", "constexpr uint32_t kCapStep")))
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "numbers.inc").write_text(numbers)
            (stage / "service.inc").write_text(body)
            subprocess.run(["clang++", "-std=c++17", "-w", "-fsanitize=address,undefined", f"-I{stage}",
                            DEVICE / "tests/pad_backlight_retry.cpp", "-o", stage / "retry"], check=True)
            return subprocess.run([stage / "retry"], capture_output=True, text=True, timeout=60)

    def test_failed_write(self):
        """A write that fails is tried again three times, and every new level, also each step of a fade, has all three."""
        run = self.run_service()
        self.assertEqual(run.returncode, 0, run.stderr[-800:])
        for what, old, new in (("a fade uses up the tries", "        tries = 0;\n", ""),
                               ("never again", "retryTimer->setTimeoutMS(kRetryMs);", ""),
                               ("without end", "tries < kRetries", "true")):
            with self.subTest(what):
                self.assertNotEqual(self.run_service((old, new)).returncode, 0)

    def test_stock_value(self):
        """2 in both places of the stock firmware; skipped without the extracted files."""
        stock = DEVICE / ".cache/stock-17.0.0.101"
        table = stock / "my_product/vendor/etc/display_brightness_config_csot-novatek.xml"
        if not table.exists() or not (stock / "live.dts").exists():
            self.skipTest("stock firmware not extracted")
        self.assertIn('<brightness_table max="1798" min="2">', table.read_text())
        tree = (stock / "live.dts").read_text(errors="replace")
        before = tree[:tree.index('"Dual dsi csot nt36532 video mode panel with DSC"')]
        self.assertTrue(before[before.rindex("qcom,mdss-dsi-bl-min-level"):].startswith("qcom,mdss-dsi-bl-min-level = <0x02>;"))


if __name__ == "__main__":
    unittest.main()
