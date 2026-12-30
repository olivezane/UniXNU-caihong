#!/usr/bin/env python3
"""The 5 V output for USB devices (PadPmicGlink.cpp) and the transmit buffers, which are only read (PadUsbDwc3.cpp)."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

PACKAGE = Path(__file__).resolve().parent.parent / "package"
PMIC = (PACKAGE / "PadPmicGlink.cpp").read_text()
USB = (PACKAGE / "PadUsbDwc3.cpp").read_text()


def function(source, head):
    start = source.index(head)
    return source[start:source.index("\n}\n", start) + 3]


def run(program):
    with tempfile.TemporaryDirectory() as folder:
        source, binary = Path(folder) / "t.cpp", Path(folder) / "t"
        source.write_text(program)
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", source, "-o", binary], check=True)
        subprocess.run([binary], check=True)


class Supply(unittest.TestCase):
    def test_limit_goes_out_before_the_output_is_switched_on(self):
        constants = "\n".join(re.findall(r"^constexpr uint32_t kUsbPropOtg(?:VbusEn|CurrLimit) .*$|^constexpr uint32_t kOtgCurrLimit .*$", PMIC, re.M))
        run(r"""
#include <cassert>
#include <cstdint>
constexpr uint32_t kUsbSet = 0x33;
""" + constants + r"""
struct SetCmd { uint32_t op, id, value; };
struct Session { SetCmd cmdQueue[16]; uint8_t cmdHead, cmdTail; int vbusBoostApplied; uint32_t vbusBoostCmdCount; };
volatile int otgLimitEnabled = 1;
""" + function(PMIC, "bool enqueueSetCmd(Session *s") + function(PMIC, "void setVbusBoost(Session *s") + r"""
int main() {
    Session s{};
    setVbusBoost(&s, true);
    assert(s.cmdTail == 2 && s.vbusBoostApplied == 1 && s.vbusBoostCmdCount == 1);
    assert(s.cmdQueue[0].op == 0x33 && s.cmdQueue[0].id == 64 && s.cmdQueue[0].value == 1300000);
    assert(s.cmdQueue[1].op == 0x33 && s.cmdQueue[1].id == 24 && s.cmdQueue[1].value == 1);
    setVbusBoost(&s, false);
    assert(s.cmdTail == 3 && s.cmdQueue[2].id == 24 && s.cmdQueue[2].value == 0 && s.vbusBoostApplied == 0);
    otgLimitEnabled = 0;
    setVbusBoost(&s, true);
    assert(s.cmdTail == 4 && s.cmdQueue[3].id == 24 && s.cmdQueue[3].value == 1);
}
""")

    def test_nothing_else_switches_the_output(self):
        helper = function(PMIC, "void setVbusBoost(Session *s")
        self.assertNotIn("kUsbPropOtgVbusEn,", PMIC.replace(helper, ""))
        self.assertEqual(len(re.findall(r"\bsetVbusBoost\(s,", PMIC)), 5)


class Buffers(unittest.TestCase):
    def test_sizes_are_only_read(self):
        # The host has its own sizes (seen on 2026-12-30); the stock driver does not write them when it starts the host.
        self.assertIn("gGlobals.va[0x300 / 4 + i]", function(USB, "static bool readTxFifos(int role)"))
        self.assertNotRegex(USB, r"gGlobals\.va\[0x3[0-3][0-9a-f] / 4[^\]]*\]\s*=[^=]")


if __name__ == "__main__":
    unittest.main()
