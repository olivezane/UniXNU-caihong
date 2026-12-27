#!/usr/bin/env python3
"""Programs that wait after every frame, start in the middle or give a frame without a picture: the real session code, and without the patch."""
import re
import shutil
import subprocess
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
IRIS = DEVICE / "sources/UniXNU-sheng/drivers/QcomIris"
CASES = ("step", "pause", "middle", "intra", "end", "closing", "silent", "deaf")
REPLACED = {"surfaceRoot": "return nullptr;", "openSurfaceClient": "return new IOUserClient;", "surfaceMethod": "return 0;",
            "processSurfaceClient": "return nullptr;", "lookupSurface": "view = {}; view.id = id; return true;", "copyFrame": ""}
# Changes that undo one part of the patch, and a case that must see each.
MUTATIONS = (
    ("closes right after the dfin", "sinceMs(s->lastInputAt) >= IdleCloseMs)", "true)", "end"),
    ("closes what cannot go on", "!(s->stepped && !s->replayable) &&", "", "pause"),
    ("dfin while closing", "taken = s->workerRunning && !s->idleClosed;", "taken = s->workerRunning;", "closing"),
    ("gives the device any first frame", "error) { s->begin = true;", "error) {", "middle"),
    ("starts at IDR pictures only", "if (!sync && !intraSample(s, sdat.body, sdat.body + sdat.size)) {", "if (!sync) {", "intra"),
    ("no drain for a missing picture", "if (quiet < SyncDrainMs ||", "if (true ||", "silent"),
    ("never lets a deaf device go", "if (quiet >= SyncLostMs) {", "if (false) {", "deaf"),
)


@unittest.skipUnless(IRIS.is_dir(), "needs the pinned sources of the video driver")
class HostStep(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.root = Path(cls.temporary.name)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def build(self, name, leave_out=(), mutation=None, sanitize="address,undefined"):
        stage = self.root / name
        for sub in ("include", "src", "kernel", "shim"):
            shutil.copytree(IRIS / sub, stage / sub)
        for patch in re.findall(r'^\s+"([\w-]+\.patch)",$', (DEVICE / "scripts/build_pad_iris_video.py").read_text(), re.M):
            if patch not in leave_out:
                subprocess.run(["patch", "--batch", "--fuzz=0", "-s", "-p1", "-i", DEVICE / "patches/iris33" / patch], cwd=stage, check=True)
        text = re.sub(r"(?m)^#include <(IOKit|libkern|kern|pexpert)/.*\n", "", (stage / "kernel/VtHost.cpp").read_text())
        for function, body in REPLACED.items():      # the picture's memory in the program
            found = list(re.finditer(r"(?m)^(?!//)[\w_():*& ]*\b" + function + r"\([^;{]*\)\s*\{", text))
            assert len(found) == 1, function
            text = text[:found[0].end()] + " " + body + text[text.index("\n}\n", found[0].end()):]
        if mutation:
            assert text.count(mutation[0]) == 1, mutation
            text = text.replace(*mutation)
        (stage / "kernel/VtHost.inc").write_text(text)
        subprocess.run(["c++", "-std=gnu++20", "-w", "-g", "-O1", "-pthread", f"-fsanitize={sanitize}", f"-I{stage / 'kernel'}", f"-I{stage / 'include'}",
                        f"-I{DEVICE / 'package/iris33'}", DEVICE / "tests/pad_video_host_step.cpp", "-o", stage / "step"], check=True)
        return stage / "step"

    @staticmethod
    def run_case(program, case):
        result = subprocess.run([program, case], text=True, capture_output=True, timeout=60, env={"ASAN_OPTIONS": "detect_leaks=0"})
        return result.returncode, result.stdout.strip(), result.stderr[-1500:]

    def test_sessions(self):
        program = self.build("new")
        with ThreadPoolExecutor(8) as pool:
            for case, result in zip(CASES, pool.map(lambda c: self.run_case(program, c), CASES)):
                with self.subTest(case=case):
                    self.assertEqual(result[:2], (0, "ok"), result)

    def test_the_old_code_fails(self):
        program = self.build("old", leave_out=("opd2404-step-decode.patch",))
        with ThreadPoolExecutor(8) as pool:
            for case, result in zip(CASES, pool.map(lambda c: self.run_case(program, c), CASES)):
                with self.subTest(case=case):
                    self.assertEqual(result[0], 1, result)

    def test_every_part_is_needed(self):
        def one(item):
            number, (name, old, new, case) = item
            return name, self.run_case(self.build(f"mutation{number}", mutation=(old, new)), case)
        with ThreadPoolExecutor(4) as pool:
            for name, result in pool.map(one, enumerate(MUTATIONS)):
                with self.subTest(mutation=name):
                    self.assertEqual(result[0], 1, result)


if __name__ == "__main__":
    unittest.main()
