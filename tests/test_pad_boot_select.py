"""The image for boot_b (firmware/BootSelect, scripts/build_persistent_boot.py): which system a start goes to, and that the stock kernel in the
image is the stock one except for the two header fields. The selection runs on the computer against made-up device trees and the tablet's own."""
import ctypes
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BUILD = runpy.run_path(str(ROOT / "scripts/build_persistent_boot.py"))
NORMAL = "androidboot.force_normal_boot=0"
ARGUMENTS = "loglevel=6 bootconfig  oplusboot.mode=reboot oplusboot.prjname=23927 rootwait init=/init"


def trailer(text, wrong=0):
    data = text.encode()
    return data + struct.pack("<2I", len(data), sum(data) + wrong) + b"#BOOTCONFIG\n"


class Select(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        library = Path(cls.directory.name) / "select.so"
        subprocess.run(["clang", "-shared", "-fPIC", "-O1", "-fsanitize=undefined", "-fsanitize-trap=undefined", "-Wall", "-Wextra", "-Werror",
                        "-DPAD_BOOT_SELECT_TEST", ROOT / "firmware/BootSelect/BootSelect.c", "-o", library], check=True)
        cls.select = ctypes.CDLL(str(library)).padBootSelect
        cls.select.argtypes = [ctypes.c_void_p]

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def start(self, config, arguments=ARGUMENTS, behind=b"", cells=2, edit=None, source=None):
        ramdisk = ctypes.create_string_buffer(b"\x02\x21\x4c\x18" * 64 + config + behind)
        first = ctypes.addressof(ramdisk)
        last = first + len(ramdisk) - 1                 # create_string_buffer adds a zero
        def number(value):
            return " ".join(f"{value >> shift & 0xffffffff:#x}" for shift in (32, 0)[2 - cells:])
        text = source or (f'/dts-v1/; / {{ model = "x"; memory {{ reg = <0 0>; }}; other {{ chosen {{ bootargs = "{NORMAL}"; }}; }}; '
                          f'chosen {{ a; bootargs = "{arguments}"; linux,initrd-end = <{number(last)}>; linux,initrd-start = <{number(first)}>; }}; }};')
        tree = subprocess.run(["dtc", "-q", "-I", "dts", "-O", "dtb", "-p", "4096"], input=text.encode(), capture_output=True,
                              check=True).stdout
        if source:
            values = {"linux,initrd-start": first, "linux,initrd-end": last, "bootargs": arguments}
            path = Path(self.directory.name) / "live.dtb"
            path.write_bytes(tree)
            for name, value in values.items():
                kind, value = ("s", [value]) if name == "bootargs" else ("x", [f"{value >> 32:x}", f"{value & 0xffffffff:x}"])
                subprocess.run(["fdtput", "-t", kind, path, "/chosen", name, *value], check=True)
            tree = path.read_bytes()
        if edit:
            tree = edit(bytearray(tree))
        memory = ctypes.create_string_buffer(len(tree) + 8)
        at = (ctypes.addressof(memory) + 7) & ~7
        ctypes.memmove(at, bytes(tree), len(tree))
        return self.select(at)

    def test_ordinary_start_is_macos(self):
        config = "androidboot.hardware=qcom\n" + NORMAL + "\nandroidboot.mode=reboot\n"
        for behind in (b"", b"\0", b"\0\0\0"):
            self.assertEqual(self.start(trailer(config), behind=behind), 1)
        self.assertEqual(self.start(trailer(config.replace("boot=0", "boot=1"))), 1)
        self.assertEqual(self.start(b"", arguments=ARGUMENTS + " " + NORMAL), 1)          # header version 3
        self.assertEqual(self.start(trailer(config.replace("=reboot", "=normal"))), 1)

    def test_recovery_is_stock(self):
        config = "androidboot.hardware=qcom\nandroidboot.mode=reboot\n"
        self.assertEqual(self.start(trailer(config)), 0)                                  # started by the recovery command in `misc`
        self.assertEqual(self.start(trailer(NORMAL + "\nandroidboot.mode=recovery\n")), 0)
        self.assertEqual(self.start(trailer(NORMAL + "\n"), arguments=ARGUMENTS.replace("=reboot", "=recovery")), 0)
        self.assertEqual(self.start(trailer(NORMAL + "\n"), arguments=ARGUMENTS + " opd2404.boot=stock"), 0)

    def test_text_as_the_bootloader_writes_it(self):
        # LinuxLoader 0x1096c: a line feed, then " key=value" and a line feed for every entry, a zero, zeros up to a multiple of 4.
        def config(*entries):
            text = "androidboot.hardware=qcom\nandroidboot.vendor.qspa=true\n\n" + "".join(f" {entry}\n" for entry in entries) + "\0"
            return trailer(text + "\0" * (-len(text) % 4))
        self.assertEqual(self.start(config("androidboot.mode=reboot", NORMAL, "androidboot.slot_suffix=_b")), 1)
        self.assertEqual(self.start(config("androidboot.mode=recovery", "androidboot.slot_suffix=_b")), 0)
        # Connected to a charger while off: never the stock system, which would mount userdata.
        charging = ARGUMENTS.replace("oplusboot.mode=reboot", "oplusboot.mode=charger")
        self.assertEqual(self.start(config("androidboot.mode=charger", NORMAL), arguments=charging), 1)
        self.assertEqual(self.start(config("androidboot.mode=charger"), arguments=charging), 0)                 # recovery
        forced = ARGUMENTS.replace(" oplusboot.mode", BUILD["CHARGER_ARGUMENTS"].decode() + " oplusboot.mode", 1)
        self.assertEqual(self.start(config("androidboot.mode=reboot", NORMAL), arguments=forced), 1)            # charger-ram.img
        # recovery-ram.img: version 3, so everything is in the command line, the text of the header first.
        header = BUILD["RECOVERY_ARGUMENTS"].decode()
        both = ARGUMENTS.replace(" oplusboot.mode", header + " oplusboot.mode", 1) + " " + NORMAL
        self.assertEqual(self.start(b"", arguments=both), 0)
        self.assertEqual(self.start(b"", arguments=both.replace(header, "")), 1)
        self.assertLess(both.index("phx_rus_conf.main_on=0"), both.index("oplusboot.mode="))

    def test_what_cannot_be_read_is_stock(self):
        good = trailer(NORMAL + "\n")
        self.assertEqual(self.start(good, cells=2), 1)
        self.assertEqual(self.start(trailer(NORMAL + "\n", wrong=1)), 0)
        self.assertEqual(self.start(trailer("x" + NORMAL + "\n")), 0)
        self.assertEqual(self.start(good, behind=b"\0" * 4), 0)
        self.assertEqual(self.start(b""), 0)
        self.assertEqual(self.start(good, edit=lambda t: b"\0" * 8 + t[8:]), 0)
        for at, value in ((8, 0xffffff00), (8, 0x39), (12, 0xffffff00), (32, 0xffffffff), (36, 0xffffffff), (4, 0x7fffffff)):
            self.assertEqual(self.start(good, edit=lambda t: t[:at] + struct.pack(">I", value) + t[at + 4:]), 0, (at, hex(value)))
        self.assertEqual(self.select(None), 0)

    def test_device_tree_of_this_tablet(self):
        path = ROOT / ".cache/stock-17.0.0.101/live.dts"
        if not path.is_file():
            self.skipTest("needs the extracted stock files")
        source = path.read_text()
        self.assertEqual(self.start(trailer(NORMAL + "\n"), source=source), 1)
        self.assertEqual(self.start(trailer("androidboot.hardware=qcom\n"), source=source), 0)


class Image(unittest.TestCase):
    def test_flash_image(self):
        path = ROOT / "out/persistent-boot/boot_b.img"
        if not path.is_file():
            self.skipTest("needs scripts/build_persistent_boot.py")
        image, stock = path.read_bytes(), BUILD["stock"]("boot")
        ours, kernel = BUILD["section"](image, 0), BUILD["section"](stock, 0)
        changed = [i for i in range(0, len(kernel), 4) if ours[i:i + 4] != kernel[i:i + 4]]
        self.assertTrue(set(changed) <= {4, 16, 20}, changed)
        self.assertEqual(len(image), len(stock))
        self.assertEqual((image[:8], image[12:4096]), (stock[:8], stock[12:4096]))       # only the kernel size
        *_, block, size = BUILD["FOOTER"].unpack(image[-64:])
        *_, old, old_size = BUILD["FOOTER"].unpack(stock[-64:])
        self.assertEqual(image[block:block + size], stock[old:old + old_size])
        memory, = struct.unpack_from("<Q", kernel, 16)
        self.assertFalse(any(ours[len(kernel):memory]))                                   # the kernel's zeroed data
        self.assertEqual(BUILD["branch_target"](struct.unpack_from("<I", ours, 4)[0], 4), (memory + 0xffff) & ~0xffff)

    def test_images_for_memory(self):
        folder = ROOT / "out/persistent-boot"
        if not (folder / "recovery-ram.img").is_file():
            self.skipTest("needs scripts/build_persistent_boot.py")
        flash, macos, recovery = ((folder / name).read_bytes() for name in ("boot_b.img", "macos-ram.img", "recovery-ram.img"))
        self.assertEqual(flash[:len(macos)], macos)                                       # what is tried is what is written
        self.assertEqual(BUILD["section"](recovery, 0), BUILD["section"](flash, 0))
        self.assertTrue(BUILD["section"](recovery, 1).startswith(BUILD["section"](BUILD["stock"]("recovery"), 1)))
        self.assertEqual(recovery[44:44 + 1536].rstrip(b"\0"), BUILD["RECOVERY_ARGUMENTS"])
        charger = (folder / "charger-ram.img").read_bytes()
        self.assertEqual(charger[44:44 + 1536].rstrip(b"\0"), BUILD["CHARGER_ARGUMENTS"])
        self.assertEqual((charger[:44], charger[44 + 1536:]), (macos[:44], macos[44 + 1536:]))


if __name__ == "__main__":
    unittest.main()
