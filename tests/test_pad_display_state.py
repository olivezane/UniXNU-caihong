#!/usr/bin/env python3
"""When the display counts as ready, and that the mark of a stuck frame never outlives the frame."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

PACKAGE = Path(__file__).resolve().parent.parent / "package"
CLEAR = "__atomic_store_n(&opd2404_dpu_stuck_since_cnt, 0ULL, __ATOMIC_RELEASE);"


class DisplayState(unittest.TestCase):
    def test_ready(self):
        """Every value the storage driver writes: the good one is ready, no failure code is."""
        tables = (PACKAGE / "PadDpuTables.inc").read_text()
        codes = sorted(set(re.findall(r"\b0xdead[0-9a-f]{4}\b", tables)))
        self.assertGreater(len(codes), 1)
        program = '#undef NDEBUG\n#include <assert.h>\n#include "PadDpuState.h"\nint main() {\n' + \
            "".join(f"    assert(!padDpuStateReady({c}u));\n" for c in ["0", "1", *codes]) + \
            "    for (uint32_t bank = 0; bank < 256; ++bank) assert(padDpuStateReady(0x80000000u | bank));\n}\n"
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "state.cpp"
            source.write_text(program)
            subprocess.run(["clang++", "-std=c++17", "-w", f"-I{PACKAGE}", source, "-o", source.with_suffix("")], check=True)
            subprocess.run([source.with_suffix("")], check=True)

    def test_one_test_for_ready(self):
        for path in PACKAGE.iterdir():
            if path.is_file():
                self.assertNotIn("native_ufs_dpu_state >> 31", path.read_text(errors="replace"), path.name)

    @staticmethod
    def left_over(text):
        """Lines that give up the waiting frame and leave the mark. It goes right after, or before in the path of a frame that was shown."""
        left = []
        for match in re.finditer(r"(?m)^ +(?:d->)?padPending = nullptr;$", text):
            shown = text.rfind("\n    padWatchLatch(false);\n", 0, match.start())
            before = text[shown:match.start()] if shown >= 0 and "\n}\n" not in text[shown:match.start()] else ""
            if CLEAR not in before + text[match.start():match.start() + 1500]:
                left.append(text.count("\n", 0, match.start()) + 1)
        return left

    def test_stuck_mark(self):
        """The watchdog restarts the tablet 24 s after the mark, so whoever gives up the waiting frame takes the mark away too."""
        marks = 0
        for name in ("PadDpuScanout.inc", "PadDpuPanel.inc"):
            text = (PACKAGE / name).read_text()
            self.assertEqual(self.left_over(text), [], name)
            for match in re.finditer(re.escape(CLEAR), text):
                with self.subTest("without one of them", file=name, line=text.count("\n", 0, match.start()) + 1):
                    self.assertTrue(self.left_over(text[:match.start()] + text[match.end():]))
                marks += 1
        self.assertEqual(marks, 5)

    def test_stuck_clock(self):
        """The watchdog compares with PadGunyahWatchdog::counter(), so the mark has to come from the same counter."""
        marks = re.findall(r"__atomic_store_n\(&opd2404_dpu_stuck_since_cnt, (?!0ULL)(.*), __ATOMIC_RELEASE\)", (PACKAGE / "PadDpuScanout.inc").read_text())
        self.assertEqual(marks, ["PadGunyahWatchdog::counter()"])


if __name__ == "__main__":
    unittest.main()
