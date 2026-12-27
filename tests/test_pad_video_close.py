#!/usr/bin/env python3
"""The video driver, with every local patch, when the firmware answers the end of a session late or never, on the computer."""
import subprocess
import unittest

import test_pad_video_size_change as base
from test_pad_video_size_change import DEVICE, FLAGS, IRIS, LINUX

SOURCES = ("IrisCore.c", "IrisSystem.c", "IrisVpu.c", "IrisSession.c", "IrisHfi.c", "IrisBuffers.c")
# What must not go missing: file, text, what is there instead.
MUTATIONS = (
    ("IrisCore.c", "        c->ops->unload_firmware(c->ops->context);\n        c->halted = true;", "        c->halted = true;"),
    ("IrisCore.c", "    if (ret && s->firmware_run == c->firmware_run) {", "    if (ret) {"),
    ("IrisCore.c", "s->firmware_run == c->firmware_run ? qcom_iris_session_close(s) : -EIO", "qcom_iris_session_close(s)"),
    ("IrisCore.c", "c->state == QcomIrisCoreInit && !qcom_iris_core_get(c);", "false;"),
    ("IrisCore.c", "    if (c->state != QcomIrisCoreError) return;\n", ""),
    ("IrisCore.c", "    fail_sessions(c, QCOM_IRIS_ERROR_STOPPED);\n    qcom_iris_core_deinit(c);\n", ""),
    ("IrisSession.c", "    if (s->closing) return 0;\n", ""),
    ("IrisSession.c", "        if (s->closing) break;", "        "),
)


@unittest.skipUnless(IRIS.is_dir() and LINUX.is_dir(), "needs the pinned sources of the video driver")
class Close(unittest.TestCase):
    setUpClass = classmethod(base.SizeChange.setUpClass.__func__)
    tearDownClass = classmethod(base.SizeChange.tearDownClass.__func__)

    def start(self, name, change=None):
        folder = self.stage / name
        folder.mkdir()
        for source in SOURCES:
            text = (self.stage / "src" / source).read_text()
            if change and change[0] == source:
                self.assertEqual(text.count(change[1]), 1, change)
                text = text.replace(change[1], change[2])
            (folder / source).write_text(text)
        subprocess.run(["cc", "-std=gnu11", *FLAGS, *self.includes, DEVICE / "tests/pad_video_close.c", *(folder / s for s in SOURCES),
                        LINUX / "iris_vpu_buffer.c", "-o", folder / "test"], check=True)
        return subprocess.run([folder / "test"], text=True, capture_output=True)

    def test_close(self):
        run = self.start("close")
        self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr[-2000:])

    def test_the_test(self):
        for i, change in enumerate(MUTATIONS):
            with self.subTest(change[1].strip()):
                self.assertNotEqual(self.start(f"changed{i}", change).returncode, 0)


if __name__ == "__main__":
    unittest.main()
