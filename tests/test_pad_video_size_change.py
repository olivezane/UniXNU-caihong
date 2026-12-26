#!/usr/bin/env python3
"""The video driver, with every local patch, through a size change inside a stream, on the computer."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
IRIS = DEVICE / "sources/UniXNU-sheng/drivers/QcomIris"
LINUX = DEVICE / ".cache/pad-qcom-iris-linux/drivers/media/platform/qcom/iris"
FLAGS = ["-w", "-g", "-fsanitize=address,undefined"]


@unittest.skipUnless(IRIS.is_dir() and LINUX.is_dir(), "needs the pinned sources of the video driver")
class SizeChange(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.stage = Path(cls.temporary.name)
        for sub in ("include", "src", "kernel", "shim"):
            shutil.copytree(IRIS / sub, cls.stage / sub)
        script = (DEVICE / "scripts/build_pad_iris_video.py").read_text()
        for name in re.findall(r'^\s+"([\w-]+\.patch)",$', script, re.M):
            subprocess.run(["patch", "--batch", "--fuzz=0", "-s", "-p1", "-i", DEVICE / "patches/iris33" / name], cwd=cls.stage, check=True)
        hfi = cls.stage / "src/IrisHfi.c"   # the one instruction of the tablet's processor
        hfi.write_text(hfi.read_text().replace('__asm__ volatile("dsb sy" ::: "memory");', "__sync_synchronize();"))
        cls.includes = [f"-I{cls.stage / sub}" for sub in ("include", "src", "kernel", "shim")] + [f"-I{LINUX}", f"-I{IRIS / 'tests'}"]

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def run_test(self, command, name):
        program = self.stage / name
        subprocess.run([*command, *FLAGS, *self.includes, "-o", program], check=True)
        self.assertIn("ok", subprocess.run([program], check=True, text=True, capture_output=True).stdout)

    def test_session(self):
        self.run_test(["cc", "-std=gnu11", DEVICE / "tests/pad_video_size_change_session.c", LINUX / "iris_vpu_buffer.c",
                       *(self.stage / "src" / f for f in ("IrisSession.c", "IrisHfi.c", "IrisBuffers.c"))], "session")

    def test_buffers(self):
        self.run_test(["c++", "-std=gnu++20", f"-I{IRIS / 'tests/kernel-stub'}", "-include", "stdlib.h",
                       "-DIOMallocZero(n)=calloc(1,n)", "-DIOFree(p,n)=free(p)",
                       self.stage / "kernel/IrisMedia.cpp", DEVICE / "tests/pad_video_size_change_media.cpp"], "buffers")


if __name__ == "__main__":
    unittest.main()
