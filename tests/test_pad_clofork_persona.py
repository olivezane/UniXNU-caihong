#!/usr/bin/env python3
"""patches/xnu/opd2404-darwin26-fcntl-persona.patch and opd2404-volfs-union.patch: the real code of the kernel that was built.

UNIXNU_XNU_SOURCE names another patched kernel source. Without one that has the patches the test is skipped.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
SOURCE = Path(os.environ.get("UNIXNU_XNU_SOURCE") or DEVICE / "out/build/opd2404/macos-27.3-26C5035r/opd2404_macos/storage-ufs-edge/tree/.cache/xnu-work")
DESCRIP, PERSONA, LOOKUP = (SOURCE / p for p in ("bsd/kern/kern_descrip.c", "bsd/kern/sys_persona.c", "bsd/vfs/vfs_lookup.c"))
MUTATIONS = (
    ("a child gets the kernel's own kinds", " && fp_clofork_optional(fp)", ""),
    ("a guarded descriptor loses the flag", "!fp->fp_guard_attrs && fp_clofork_optional(fp)", "fp_clofork_optional(fp)"),
    ("F_GETFD hides the flag", "((fp->fp_flags & FP_CLOFORK) ? FD_CLOFORK : 0)", "0"),
    ("the copy has no flag", "cmd == F_DUPFD_CLOFORK ? FP_CLOFORK : 0", "0"),
    ("another entitlement", "IOCurrentTaskHasEntitlement(PERSONA_PROC_INFO_ENTITLEMENT)", "IOCurrentTaskHasEntitlement(PERSONA_MGMT_ENTITLEMENT)"),
    ("an earlier program counts as the caller", "(int)token.val[7] != proc_pidversion(self)", "false"),
    ("the process stays referenced", "\tproc_rele(target);\n", ""),
)


def cut(text, function):
    found = re.search(r"(?m)^static \w+\n" + function + r"\(", text)
    assert found, function
    return text[found.start():text.index("\n}\n", found.end()) + 3]


@unittest.skipUnless(PERSONA.exists() and "kpersona_pidinfo_audit_token_syscall" in PERSONA.read_text(), "no kernel source with the patches")
class Darwin26(unittest.TestCase):
    def run_with(self, mutation=None):
        descrip, persona = DESCRIP.read_text(), PERSONA.read_text()
        start = descrip.index("\tcase F_DUPFD:\n\tcase F_DUPFD_CLOEXEC:")
        parts = {"clofork.inc": cut(descrip, "fp_clofork_optional"), "cases.inc": descrip[start:descrip.index("\tcase F_GETFL:", start)],
                 "persona.inc": cut(persona, "kpersona_pidinfo_audit_token_syscall")}
        if mutation:
            assert sum(t.count(mutation[0]) for t in parts.values()) == 1, mutation
            parts = {name: t.replace(*mutation) for name, t in parts.items()}
        names = re.findall(r"(?m)^#define (?:F_DUPFD\w*|F_GETFD|F_SETFD|FD_CLO\w+)\s.*$", (SOURCE / "bsd/sys/fcntl.h").read_text()) + \
            re.findall(r"(?m)^#define PERSONA_(?:OP_PIDINFO_AUDIT_TOKEN|\w+_ENTITLEMENT)\s.*$", (SOURCE / "bsd/sys/persona.h").read_text())
        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            for name, text in {**parts, "names.inc": "\n".join(names) + "\n"}.items():
                (stage / name).write_text(text)
            subprocess.run(["clang", "-std=gnu17", "-w", "-g", "-fsanitize=address,undefined", f"-I{stage}", DEVICE / "tests/pad_clofork_persona.c",
                            "-o", stage / "run"], check=True)
            return subprocess.run([stage / "run"], capture_output=True, text=True)

    def test_calls(self):
        run = self.run_with()
        self.assertEqual(run.returncode, 0, run.stderr[-1500:])

    def test_mutations(self):
        for what, old, new in MUTATIONS:
            with self.subTest(what):
                self.assertNotEqual(self.run_with((old, new)).returncode, 0)

    def test_volume_path(self):
        """Down one layer at a time, and always exactly one mount busy."""
        text = LOOKUP.read_text()
        text = text[text.index("\nvfs_getrealpath_with_vp("):]
        fallback = text[text.index("\tif (error == ENOENT && (mp->mnt_flag & MNT_UNION)"):text.index("#endif /* CONFIG_UNION_MOUNTS */\n\tvfs_unbusy(mp);")]
        program = """#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#define MNT_UNION 32
#define NULLVP NULL
#define LK_NOWAIT 1
typedef struct mount *mount_t; typedef struct vnode { mount_t v_mount; } *vnode_t;
struct mount { int mnt_flag; vnode_t mnt_vnodecovered; int busy, refuse, file; };
static mount_t vnode_mount(vnode_t v) { return v->v_mount; }
static int vfs_busy(mount_t m, int f) { if (m->refuse) return ENOENT; ++m->busy; return 0; }
static void vfs_unbusy(mount_t m) { --m->busy; }
static int find(mount_t mp, int file) { int error;
unionget:
    assert(mp->busy == 1);
    error = mp->file == file ? 0 : ENOENT;
""" + fallback + """
    vfs_unbusy(mp);
    return error; }
int main(void) {
    struct mount low = {0, NULL, 0, 0, 7}; struct vnode at = {&low}; struct mount top = {MNT_UNION, &at, 1, 0, 5};
    assert(find(&top, 5) == 0 && !top.busy && !low.busy);
    top.busy = 1; assert(find(&top, 7) == 0 && !top.busy && !low.busy);
    top.busy = 1; assert(find(&top, 9) == ENOENT && !top.busy && !low.busy);
    top.busy = 1; low.refuse = 1; assert(find(&top, 7) == ENOENT && !top.busy && !low.busy);
    top.busy = 1; low.refuse = 0; top.mnt_flag = 0; assert(find(&top, 7) == ENOENT && !top.busy && !low.busy);
    top.busy = 1; top.mnt_flag = MNT_UNION; top.mnt_vnodecovered = NULL; assert(find(&top, 7) == ENOENT && !top.busy);
    return 0; }
"""
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "volume.c"
            source.write_text(program)
            subprocess.run(["clang", "-w", "-fsanitize=address,undefined", source, "-o", source.with_suffix("")], check=True)
            run = subprocess.run([source.with_suffix("")], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr[-1500:])


if __name__ == "__main__":
    unittest.main()
