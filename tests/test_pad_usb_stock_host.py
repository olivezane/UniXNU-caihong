#!/usr/bin/env python3
"""package/PadUsbStockHost.h: the registers that the stock firmware writes around the start of the USB host, and where the driver uses them."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

PACKAGE = Path(__file__).resolve().parent.parent / "package"
USB = (PACKAGE / "PadUsbDwc3.cpp").read_text()
PROGRAM = r"""
#include "PadUsbStockHost.h"
#include <cassert>
#include <cstring>
static uint32_t r[kPadDwcWindow / 4], before[kPadDwcWindow / 4];
// Every register except the listed ones is as before.
static void only(std::initializer_list<uint32_t> regs) {
    for (uint32_t i = 0; i < kPadDwcWindow / 4; ++i) {
        bool listed = false;
        for (uint32_t reg : regs) listed |= reg == i * 4;
        if (!listed) assert(r[i] == before[i]);
    }
}
static void fill(uint32_t v) { for (auto &x : r) x = v; memcpy(before, r, sizeof(r)); }
int main() {
    for (uint32_t v : {0u, ~0u}) {
        fill(v); padUsbForceGen1(r); only({0x1024}); assert(r[0x1024 / 4] == (v | 0x400));
        fill(v); padUsbClockGating(r); only({0x110}); assert(r[0x110 / 4] == (v & ~1u));
        fill(v); padUsbHostStarting(r, true); only({0x200, 0x11c, 0x12c, 0x60c});
        assert(r[0x200 / 4] == (v | 0x100));
        assert(r[0x11c / 4] == (((v | 0x100) & 0xff1fffff) | 0x200000));
        assert(r[0x12c / 4] == (v | 0x20000));
        assert(r[0x60c / 4] == (v | 0x10000));
        fill(v); padUsbHostStarting(r, false); only({0x200, 0x11c, 0x12c}); assert(r[0x11c / 4] == (v | 0x100));
        fill(v); padUsbHostSuspendPhy(r, true); only({0x2c0}); assert(r[0x2c0 / 4] == (v | 0x20000));
        padUsbHostSuspendPhy(r, false); assert(r[0x2c0 / 4] == (v & ~0x20000u));
    }
}
"""


def function(head):
    start = USB.index(head)
    return USB[start:USB.index("\n}\n", start) + 3]


class StockHost(unittest.TestCase):
    def test_registers(self):
        with tempfile.TemporaryDirectory() as folder:
            source, binary = Path(folder) / "t.cpp", Path(folder) / "t"
            source.write_text(PROGRAM.replace("#include <cstring>", "#include <cstring>\n#include <initializer_list>"))
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", PACKAGE, source, "-o", binary], check=True)
            subprocess.run([binary], check=True)

    def test_order(self):
        role = function("static void setCoreRole(int role)")
        self.assertLess(role.index("~((1u << 6) | (1u << 8))"), role.index("padUsbHostStarting("))
        host = function("static void enterHost()")
        self.assertLess(host.index("host->start(nub)"), host.index("padUsbHostSuspendPhy(gGlobals.va, true)"))
        leave = function("static void leaveRole(int role)")
        self.assertLess(leave.index("gHostNub->terminate"), leave.index("padUsbHostSuspendPhy(gGlobals.va, false)"))
        self.assertLess(USB.index("!firstSettings() ||"), USB.index("kernel_thread_start(roleThread"))

    def test_every_use_can_be_switched_off(self):
        for line in USB.splitlines():
            if re.search(r"padUsb(ForceGen1|HostSuspendPhy)\(", line):
                self.assertTrue("if (gStockHost)" in line or line.startswith("        padUsb"), line)

    def test_no_core_reset_on_this_version(self):
        limit = int(re.search(r"gDwc3Ver < \(gStockHost \? (0x[0-9a-f]+)u", USB)[1], 16)
        self.assertFalse(0x3139302A < limit)
        self.assertTrue(0x31383061 < limit)

    def test_voltage_of_the_phy(self):
        self.assertIn('{"ldog3", 880}', USB)


if __name__ == "__main__":
    unittest.main()
