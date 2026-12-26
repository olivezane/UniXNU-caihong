#!/usr/bin/env python3
"""A connection to the video codecs outlives the program that opened it: the real driver file on the computer, and without the patch."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
IRIS = DEVICE / "sources/UniXNU-sheng/drivers/QcomIris"
HEADERS = ("IOKit/IOService.h", "IOKit/IOUserClient.h", "IOKit/IOBufferMemoryDescriptor.h", "IOKit/IOSharedDataQueue.h", "IOKit/IOLib.h",
           "libkern/c++/OSMetaClass.h", "mach/kmod.h", "pexpert/pexpert.h", "sys/errno.h", "sys/sysctl.h")


@unittest.skipUnless(IRIS.is_dir(), "needs the pinned sources of the video driver")
class LateCalls(unittest.TestCase):
    def run_driver(self, leave_out=()):
        with tempfile.TemporaryDirectory() as temporary:
            stage = Path(temporary)
            for sub in ("include", "src", "kernel", "shim"):
                shutil.copytree(IRIS / sub, stage / sub)
            script = (DEVICE / "scripts/build_pad_iris_video.py").read_text()
            for name in re.findall(r'^\s+"([\w-]+\.patch)",$', script, re.M):
                if name not in leave_out:
                    subprocess.run(["patch", "--batch", "--fuzz=0", "-s", "-p1", "-i", DEVICE / "patches/iris33" / name], cwd=stage, check=True)
            driver = stage / "kernel/VtParavirt.cpp"
            if leave_out:       # the test reads the counter that the patch adds
                driver.write_text(driver.read_text().replace("volatile uint32_t vt_paravirt_closes;",
                                                             "volatile uint32_t vt_paravirt_closes, vt_paravirt_late;"))
            for header in HEADERS:      # the test file declares what the driver needs of the kernel
                (stage / "stub" / header).parent.mkdir(parents=True, exist_ok=True)
                (stage / "stub" / header).touch()
            program = stage / "late"
            subprocess.run(["c++", "-std=gnu++20", "-w", "-g", "-pthread", "-fsanitize=address,undefined", f"-I{stage / 'stub'}",
                            f"-I{stage / 'kernel'}", DEVICE / "tests/pad_video_late_calls.cpp", "-o", program], check=True)
            return subprocess.run([program], text=True, capture_output=True, timeout=60, env={"ASAN_OPTIONS": "detect_leaks=0"})

    def test_calls_end_before_the_sessions_go(self):
        result = self.run_driver()
        self.assertEqual((result.returncode, result.stdout), (0, "ok\n"), result.stderr[-2000:])

    def test_the_test_sees_the_fault(self):
        result = self.run_driver(leave_out=("opd2404-late-calls.patch",))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("heap-use-after-free", result.stderr)


if __name__ == "__main__":
    unittest.main()
