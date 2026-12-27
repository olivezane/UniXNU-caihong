#!/usr/bin/env python3
"""The pixel buffers the video driver asks VideoToolbox for have as much memory as the decoder's own ones."""
import plistlib
import subprocess
import unittest

import test_pad_video_size_change as base
from test_pad_video_size_change import DEVICE, FLAGS, IRIS, LINUX


@unittest.skipUnless(IRIS.is_dir() and LINUX.is_dir(), "needs the pinned sources of the video driver")
class SurfaceSize(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        base.SizeChange.setUpClass.__func__(cls)
        text = (cls.stage / "kernel/VtHost.cpp").read_text()
        start = text.index("void pixelBufferAttributes(Session *s) {")
        (cls.stage / "Attributes.inc").write_text(text[start:text.index("\n}\n", start) + 3])
        includes = [*cls.includes, f"-I{cls.stage}", f"-I{DEVICE / 'package/iris33'}"]
        for source in (cls.stage / "src/IrisBuffers.c", LINUX / "iris_vpu_buffer.c"):
            subprocess.run(["cc", "-std=gnu11", *FLAGS, *includes, "-c", source, "-o", cls.stage / (source.stem + ".o")], check=True)
        cls.program = cls.stage / "surface"
        subprocess.run(["c++", "-std=gnu++20", *FLAGS, *includes, DEVICE / "tests/pad_video_surface_size.cpp", cls.stage / "IrisBuffers.o",
                        cls.stage / "iris_vpu_buffer.o", "-o", cls.program], check=True)

    tearDownClass = classmethod(base.SizeChange.tearDownClass.__func__)

    def ask(self, *arguments):
        message = subprocess.run([self.program, *map(str, arguments)], check=True, capture_output=True).stdout
        return plistlib.loads(message[message.index(b"bplist00"):])

    def test_formula(self):
        self.assertIn("ok", subprocess.run([self.program, "sizes"], check=True, capture_output=True, text=True).stdout)

    def test_message(self):
        for width, height, ten, memory in ((854, 480, 0, 651264), (640, 480, 0, 466944), (1920, 1080, 1, 6270976), (3840, 2160, 1, 25071616)):
            wish = self.ask(width, height, ten, 1)
            self.assertEqual((wish["Width"], wish["Height"], wish["PlaneAlignment"]), (width, height, 4096))
            self.assertEqual(wish["IOSurfaceProperties"], {"IOSurfaceAllocSize": memory})
            self.assertEqual(wish.get("ExtendedPixelsBottom", 0), -height % 32)
        self.assertEqual(self.ask(854, 480, 0, 0)["IOSurfaceProperties"], {})      # vt-direct=0: as before


if __name__ == "__main__":
    unittest.main()
