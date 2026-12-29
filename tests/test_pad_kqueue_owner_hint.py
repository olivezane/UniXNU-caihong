#!/usr/bin/env python3
"""The owner hint of macOS 27 (patches/xnu/opd2404-kqueue-owner-probe.patch): the real workloop filter of the kernel that was built.

UNIXNU_XNU_SOURCE names another patched kernel source. Without one the test is skipped.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
SOURCE = Path(os.environ.get("UNIXNU_XNU_SOURCE") or DEVICE / "out/build/opd2404/macos-27.3-26C5035r/opd2404_macos/storage-ufs-edge/tree/.cache/xnu-work")
FUNCTIONS = ("filt_wlupdate", "filt_wlremember_last_update", "filt_wlattach", "filt_wlvalidate_kev_flags", "filt_wltouch")
MUTATIONS = (
    ("the question stays as a wake-up", "if (error == EOWNERHINTED) {\n\t\t\terror = 0;", "if (false) {\n\t\t\terror = 0;"),
    ("a waiting thread is woken", "if (hint && op == FILT_WLTOUCH) {", "if (false) {"),
    ("no thread while the hint stands", "NOTE_WL_THREAD_REQUEST && kqwl->kqwl_owner_hinted) {", "NOTE_WL_THREAD_REQUEST && false) {"),
    ("a real owner is taken for a hint", "\t\t\tkqwl->kqwl_owner_hinted = false;\n\t\t}\n\t} else {", "\t\t}\n\t} else {"),
    ("a hint replaces an owner", "if (hint && (cur_owner || kqr_thread(kqr) || !new_owner)) {", "if (false) {"),
    ("the owner that stays loses its reference", "\t\tnew_owner = cur_owner;\n\t\tgoto out;", "\t\tgoto out;"),
    ("no owner at all", "if (hint && (cur_owner || kqr_thread(kqr) || !new_owner)) {", "if (hint) {"),
)


def cut(text, function):
    found = re.search(r"(?m)^static (?:inline )?\w+\n" + function + r"\(", text)
    assert found, function
    return text[found.start():text.index("\n}\n", found.end()) + 3]


@unittest.skipUnless((SOURCE / "bsd/kern/kern_event.c").exists(), "no kernel source")
class OwnerHint(unittest.TestCase):
    def run_with(self, mutation=None):
        text = (SOURCE / "bsd/kern/kern_event.c").read_text()
        if mutation:
            assert text.count(mutation[0]) == 1, mutation
            text = text.replace(*mutation)
        notes = re.findall(r"(?m)^#define NOTE_WL_\w+ .*$", (SOURCE / "bsd/sys/event_private.h").read_text())
        codes = re.findall(r"(?m)^#define (?:EPREEMPTDISABLED|EOWNERHINTED) .*$", text)
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            (stage / "notes.inc").write_text("\n".join([*notes, *codes, ""]))
            (stage / "filter.inc").write_text("\n".join(cut(text, f) for f in FUNCTIONS))
            subprocess.run(["clang", "-std=gnu17", "-w", "-g", "-fsanitize=address,undefined", f"-I{stage}", DEVICE / "tests/pad_kqueue_owner_hint.c",
                            "-o", stage / "hint"], check=True)
            return subprocess.run([stage / "hint"], capture_output=True, text=True)

    def test_filter(self):
        run = self.run_with()
        self.assertEqual(run.returncode, 0, run.stderr[-1500:])

    def test_mutations(self):
        for what, old, new in MUTATIONS:
            with self.subTest(what):
                self.assertNotEqual(self.run_with((old, new)).returncode, 0)


if __name__ == "__main__":
    unittest.main()
