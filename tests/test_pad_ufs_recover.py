# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Runs tests/pad_ufs_reset.cpp and tests/pad_ufs_recover.cpp. The second needs the RootCommands.h of a build."""
from pathlib import Path
import os
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent
CXX = os.environ.get("CXX", "c++")


def newest_driver():
    found = [p for p in ROOT.glob("out/build/**/opd2404-direct-ufs/ShengUfs/RootCommands.h") if "padUfsRecover" in p.read_text()]
    return max(found, key=lambda p: p.stat().st_mtime).parent if found else None


class UfsReset(unittest.TestCase):
    def build(self, directory, source, *flags):
        binary = Path(directory) / source.stem
        subprocess.run([CXX, "-std=c++17", "-g", "-O1", "-Wall", "-I", str(directory), *flags, str(source), "-o", str(binary)], check=True)
        return binary

    def test_sequence(self):
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([self.build(directory, ROOT / "tests/pad_ufs_reset.cpp", "-Wextra", "-fsanitize=address,undefined", "-I", str(ROOT / "package"))], check=True)

    def test_threads(self):
        driver = newest_driver()
        if not driver:
            self.skipTest("no build with the reset in out/build")
        text = (ROOT / "package/DirectUfsData.inc").read_text()
        part = text[text.index("struct PadAsyncReq {"):text.index('extern "C" unsigned opd2404_ufs_report (')]
        with tempfile.TemporaryDirectory() as directory:
            # Copies in which the ARM barriers are those of this computer.
            files = {"AsyncPart.inc": part}
            for origin in (driver, ROOT / "package"):
                for name in ("*.h", "PadUfs*.inc"):
                    files |= {p.name: p.read_text() for p in origin.glob(name)}
            for name, text in files.items():
                text = re.sub(r'__asm__ volatile \("(dsb|dmb|isb)[^;]*;', "__atomic_thread_fence (__ATOMIC_SEQ_CST);", text)
                (Path(directory) / name).write_text(text)
            source = ROOT / "tests/pad_ufs_recover.cpp"
            seconds = os.environ.get("PAD_UFS_SECONDS", "20")
            binary = self.build(directory, source, "-fsanitize=address,undefined", "-pthread", "-Wno-unused", "-Wno-attributes")
            runs = [subprocess.Popen([binary, seconds, seed], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) for seed in ("1", "2", "3")]
            runs += [subprocess.Popen([binary, "1", seed, how], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                     for seed in ("1", "2", "3") for how in ("chip", "link")]
            for run in runs:
                out = run.communicate(timeout=int(seconds) + 90)[0]
                self.assertEqual(run.returncode, 0, out[-4000:])
                self.assertTrue(out.endswith("ok\n"), out[-4000:])
                print("\n".join(line for line in out.splitlines() if line.startswith(("rounds", "stopped"))))


if __name__ == "__main__":
    unittest.main()
