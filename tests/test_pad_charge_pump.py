#!/usr/bin/env python3
"""package/PadSc8547.cpp: what is written to the two charge pumps, against the stock driver (oplus_chg_v2.ko, SETTING_REASON_PDQC)."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
# sc8547_voocphy_hw_setting (0x276c8c) and sc8547_slave_hw_setting (0x2679ec) for reason 5; register 7 with the chip 0x67 and with another.
# 0x36 in register 4 is ovp_reg of live.dts.
STOCK = {
    ("master", 0x67): "00=2e 02=01 04=36 07=00 09=10 11=00 2b=00",
    ("master", 0x00): "00=2e 02=01 04=36 07=04 09=10 11=00 2b=00",
    ("slave", 0x67): "02=01 04=36 07=01 09=00 11=00 2b=00",
    ("slave", 0x00): "02=01 04=36 07=05 09=00 11=00 2b=00",
}
PROGRAM = """
#include <cstdint>
#include <cstdio>
#include <cstdlib>
struct { bool present[2]; uint8_t devId[2]; uint32_t pdqcCalls; } gSc;
%s
static bool scWriteReg(unsigned, uint8_t reg, uint8_t value) { printf("%%02x=%%02x ", reg, value); return true; }
static void refreshRegsLocked(unsigned) {}
%s
int main(int, char **argv) {
    const int which = atoi(argv[1]);
    gSc.present[which] = true; gSc.devId[which] = strtoul(argv[2], nullptr, 0);
    return !applyPdqcLocked();
}
"""


class ChargePump(unittest.TestCase):
    def test_writes(self):
        text = (DEVICE / "package/PadSc8547.cpp").read_text()

        def part(first):
            return text[text.index(first):text.index("\n}\n", text.index(first)) + 3]
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "pump.cpp").write_text(PROGRAM % (part("constexpr uint8_t kChipReg"), part("bool applyPdqcLocked()")))
            subprocess.run(["clang++", "-std=gnu++20", stage / "pump.cpp", "-o", stage / "pump"], check=True)
            for (which, chip), want in STOCK.items():
                with self.subTest(which=which, chip=chip):
                    out = subprocess.run([stage / "pump", str(int(which == "slave")), hex(chip)], check=True, capture_output=True, text=True).stdout
                    self.assertEqual(out.strip(), want)
                    self.assertFalse(int(re.search("07=(..)", out)[1], 16) & 0x80, "the pump would run")


if __name__ == "__main__":
    unittest.main()
