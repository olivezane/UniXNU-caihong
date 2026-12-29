#!/usr/bin/env python3
"""package/PadSpmiOwner.h: the arbiter channel of a peripheral and whether it is ours."""
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
PROGRAM = r"""
#include "PadSpmiOwner.h"
#include <cassert>
#include <cstdio>
int main() {
    const uint32_t p = 0x7fd, other = 0x1ee;
    auto entry = [](uint32_t peripheral) { return peripheral << 8 | 0xf00000ffu; };   // bits outside the field must not count
    auto is = [](PadSpmiChannel c, int apid, bool ours) { return c.apid == apid && c.ours == ours; };
    { uint32_t map[] = {entry(other), entry(p)}, owner[] = {0, 0}; assert(is(padSpmiChannel(map, owner, 2, p), 1, true)); }
    { uint32_t map[] = {entry(other), entry(p)}, owner[] = {0, 3}; assert(is(padSpmiChannel(map, owner, 2, p), 1, false)); }
    { uint32_t map[] = {entry(p), entry(p)}, owner[] = {3, 0xf8}; assert(is(padSpmiChannel(map, owner, 2, p), 1, true)); }
    { uint32_t map[] = {entry(p), entry(p)}, owner[] = {0, 3}; assert(is(padSpmiChannel(map, owner, 2, p), 0, true)); }
    { uint32_t map[] = {entry(p), entry(p)}, owner[] = {3, 2}; assert(is(padSpmiChannel(map, owner, 2, p), 0, false)); }
    { uint32_t map[] = {entry(other), entry(p)}, owner[] = {0, 0}; assert(is(padSpmiChannel(map, owner, 1, p), -1, false)); }
    assert(is(padSpmiChannel(nullptr, nullptr, 0, p), -1, false));
    puts("spmi owner: 7 cases");
}
"""


class SpmiOwner(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "owner.cpp").write_text(PROGRAM)
            subprocess.run(["clang++", "-std=gnu++20", "-Wall", "-Werror", "-fsanitize=address,undefined", f"-I{DEVICE / 'package'}",
                            stage / "owner.cpp", "-o", stage / "owner"], check=True)
            subprocess.run([stage / "owner"], check=True)

    def test_repeater_writes_only_when_ours(self):
        text = (DEVICE / "package/PadUsbDwc3.cpp").read_text()
        body = text[text.index("bool repeater(bool init, bool host) {"):]
        body = body[:body.index("\n}\n")]
        # The channel is mapped for writing only behind the check.
        self.assertLess(body.index("bool ok = channel.ours &&"), body.index("mapRegion(chn"))


if __name__ == "__main__":
    unittest.main()
