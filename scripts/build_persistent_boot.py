#!/usr/bin/env python3
"""Build the image for boot_b: macOS starts without a computer, and the official recovery still starts. Host only; writes to no device.

The recovery partition has no kernel of its own, the bootloader takes the one in `boot` (firmware/BootSelect/BootSelect.c). So the stock kernel
stays, at the place where the bootloader puts it, and our firmware is appended. Results in out/persistent-boot/ (vendor files: never commit them):

  boot_b.img         the whole partition, for `fastboot flash boot_b`
  recovery-ram.img   for `fastboot boot`, writes nothing: the same kernel section with the ramdisk of the official recovery
  macos-ram.img      for `fastboot boot`, writes nothing: the used part of boot_b.img, takes the way of an ordinary start
  charger-ram.img    the same with the words for a start by the charger, which must also lead to macOS

usage: build_persistent_boot.py --firmware out/known-good/NAME/boot.img
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
STOCK = ROOT / ".cache/stock-17.0.0.101"
SOURCE = ROOT / "firmware/BootSelect/BootSelect.c"
# From the stock OTA package, checked by scripts/extract_stock_ota.py as well.
HASHES = {"boot": "e4890b8e56832c75a9a6f8d583c8dbb3d120464a9e725aa4bd15afc412ee0ee9",
          "recovery": "40ebbb5521af472a945a504e85877ebad6633df8baa1e8e4da9bcedf52fc0a48"}
PARTITION = 192 << 20                                  # boot_b
FD_BASE, FD_SIZE, SHIM = 0xA7100000, 0x400000, 0x70    # sources/uefi-caihong: Resources/Configs/caihong.toml, BootShim.S
SELECT_SPACE = 0x4000                                  # our code and its stack; the firmware follows
PAGE = 4096
# The command line of recovery-ram.img. The bootloader puts it in front of its own arguments (LinuxLoader, CatCmdLine). It takes this start for an
# ordinary one and says so in oplusboot.mode, and then the stock boot monitor stops a system that is not Android after 240 s. The monitor reads the
# first phx_rus_conf.main_on (STOCK/vendor_boot, oplus_bsp_dfr_phoenix.ko: phoenix_hlos_watchdog_init). A real start of the recovery is not watched.
RECOVERY_ARGUMENTS = b"opd2404.boot=stock androidboot.mode=recovery phx_rus_conf.main_on=0"
CHARGER_ARGUMENTS = b"androidboot.mode=charger oplusboot.mode=charger"
FOOTER = struct.Struct(">4s2I3Q28x")                   # AvbFooter


def sha(data):
    return hashlib.sha256(data).hexdigest()


def pages(size):
    return (size + PAGE - 1) & ~(PAGE - 1)


def stock(name):
    path = STOCK / f"images/{name}.img"
    if not path.is_file():
        raise SystemExit(f"{path} is missing: scripts/extract_stock_ota.py PACKAGE --output {path.parent} {name}")
    data = path.read_bytes()
    if sha(data) != HASHES[name]:
        raise SystemExit(f"{path} is not the image of the stock package")
    return data


def section(image, field):
    """The kernel (0) or the ramdisk (1) of a version 3 or 4 boot image."""
    if image[:8] != b"ANDROID!" or struct.unpack_from("<I", image, 40)[0] not in (3, 4):
        raise SystemExit("Not a version 3 or 4 boot image")
    sizes = struct.unpack_from("<2I", image, 8)
    start = PAGE + (pages(sizes[0]) if field else 0)
    return image[start:start + sizes[field]]


def firmware_volume(image):
    data = zlib.decompressobj(31).decompress(section(image, 0))
    volume = data[SHIM:]
    if struct.unpack_from("<2Q", data, 8) != (FD_BASE, SHIM + FD_SIZE) or len(volume) != FD_SIZE or volume[0x28:0x2c] != b"_FVH":
        raise SystemExit("The firmware image does not hold the shim and firmware volume that this script knows")
    return volume


def compile_select(defines):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        (work / "link.ld").write_text("SECTIONS { . = 0; .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) } .bss : { *(.bss*) } "
                                      "end = .; /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) } }")
        subprocess.run(["clang", "--target=aarch64-none-elf", "-Os", "-Wall", "-Wextra", "-Werror", "-ffreestanding", "-fno-builtin", "-fpie",
                        "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-mgeneral-regs-only", "-mstrict-align", "-mcmodel=tiny",
                        "-DPAD_STR2(x)=#x", "-DPAD_STR(x)=PAD_STR2(x)", *(f"-D{k}={v:#x}" for k, v in defines.items()),
                        "-c", SOURCE, "-o", work / "select.o"], check=True)
        subprocess.run(["ld.lld", "-T", work / "link.ld", "-e", "padBootEntry", work / "select.o", "-o", work / "select.elf"], check=True)
        relocations = subprocess.run(["llvm-readelf", "-r", work / "select.elf"], check=True, capture_output=True, text=True).stdout
        symbols = subprocess.run(["llvm-nm", work / "select.elf"], check=True, capture_output=True, text=True).stdout
        subprocess.run(["llvm-objcopy", "-O", "binary", "-j", ".text", work / "select.elf", work / "select.bin"], check=True)
        code = (work / "select.bin").read_bytes()
    end = int(re.search(r"^(\w+) \w end$", symbols, re.M)[1], 16)
    entry = int(re.search(r"^(\w+) \w padBootEntry$", symbols, re.M)[1], 16)
    if "no relocations" not in relocations or entry or end > SELECT_SPACE:
        raise SystemExit(f"The boot selection must start at 0, need no relocation and fit into {SELECT_SPACE:#x} bytes")
    return code


def branch_target(word, at):
    if word >> 26 != 0b000101:
        raise SystemExit("The stock kernel does not start with the branch that this script knows")
    return at + 4 * (((word & 0x3ffffff) ^ 0x2000000) - 0x2000000)


def combine(kernel, volume):
    """The stock kernel with its first branch and its size changed, our selection behind its memory, then the firmware."""
    offset, memory = struct.unpack_from("<2Q", kernel, 8)
    if kernel[56:60] != b"ARM\x64" or offset or len(kernel) > memory:
        raise SystemExit("The stock kernel has another header than this script knows")
    entry = branch_target(struct.unpack_from("<I", kernel, 4)[0], 4)
    select = (memory + 0xffff) & ~0xffff               # past the kernel's zeroed data, which it clears when it starts
    code = compile_select({"PAD_FD_BASE": FD_BASE, "PAD_FD_SIZE": FD_SIZE, "PAD_FIRMWARE_OFFSET": SELECT_SPACE,
                           "PAD_KERNEL_ENTRY": entry, "PAD_SELECT_OFFSET": select})
    image = bytearray(select + SELECT_SPACE + FD_SIZE)
    image[:len(kernel)] = kernel
    image[select:select + len(code)] = code
    image[select + SELECT_SPACE:] = volume
    struct.pack_into("<I", image, 4, 0x14000000 | (select - 4) // 4)
    struct.pack_into("<Q", image, 16, len(image))      # the bootloader keeps this much memory for the image (LinuxLoader 0x7a0c)
    return bytes(image), select, entry


def partition(boot, kernel):
    """The stock partition with another kernel. The signed block and the footer stay: `boot` is a chained partition, and without them the unlocked
    bootloader reports broken metadata and does not start. A wrong hash it accepts (LinuxLoader 0x33b7c: results 0, 3, 4 and 5)."""
    magic, major, minor, _, block, size = FOOTER.unpack(boot[-FOOTER.size:])
    if len(boot) != PARTITION or magic != b"AVBf" or boot[block:block + 4] != b"AVB0" or section(boot, 1):
        raise SystemExit("The stock boot partition differs from the one this script knows")
    header = bytearray(boot[:PAGE])
    struct.pack_into("<I", header, 8, len(kernel))
    image = bytes(header) + kernel.ljust(pages(len(kernel)), b"\0")
    end = len(image)
    image += boot[block:block + size]
    return image.ljust(PARTITION - FOOTER.size, b"\0") + FOOTER.pack(magic, major, minor, end, end, size)


def ram_image(boot, kernel, ramdisk, cmdline):
    # Version 3: for version 4 the bootloader takes the ramdisk of init_boot instead of ours.
    header = struct.pack("<8s4I16xI1536s", b"ANDROID!", len(kernel), len(ramdisk), struct.unpack_from("<I", boot, 16)[0], 1580, 3, cmdline)
    return header.ljust(PAGE, b"\0") + kernel.ljust(pages(len(kernel)), b"\0") + ramdisk.ljust(pages(len(ramdisk)), b"\0")


def recovery_config():
    """The bootconfig that version 3 leaves out: the part of vendor_boot, and the display and touch panel of this tablet again, because the
    command line of version 3 also carries the androidboot entries and Linux cuts it at 2048 bytes."""
    vendor = (ROOT.parent / "inputs/firmware/stock/vendor_boot_b.img").read_bytes()
    ramdisk, = struct.unpack_from("<I", vendor, 24)
    header, tree = struct.unpack_from("<2I", vendor, 2096)
    table, _, _, size = struct.unpack_from("<4I", vendor, 2112)
    at = pages(header) + pages(ramdisk) + pages(tree) + pages(table)
    text = vendor[at:at + size].decode()
    arguments = re.search(r'bootargs = "(.*)";', (STOCK / "live.dts").read_text())[1].split()
    for name in ("msm_drm.dsi_display0", "oplus_bsp_tp_custom.dsi_display0", "touch_panel0"):
        value, = (a.split("=", 1)[1] for a in arguments if a.startswith(name + "="))
        text += f'kernel.{name} = "{value}"\n'
    text += "androidboot.slot_suffix=_b\nandroidboot.boot_devices=soc/1d84000.ufshc\nandroidboot.dynamic_partitions=true\n"
    data = text.encode()
    data += bytes(-len(data) % 4)
    return data + struct.pack("<2I", len(data), sum(data)) + b"#BOOTCONFIG\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--firmware", type=Path, required=True, help="boot.img of the version that is installed")
    parser.add_argument("--output", type=Path, default=ROOT / "out/persistent-boot")
    opts = parser.parse_args()
    boot, recovery, source = stock("boot"), stock("recovery"), opts.firmware.read_bytes()
    if section(recovery, 0):
        raise SystemExit("This recovery has its own kernel")
    kernel = section(boot, 0)
    volume = firmware_volume(source)
    combined, select, entry = combine(kernel, volume)
    flash = partition(boot, combined)
    macos = flash[:PAGE + pages(len(combined))]
    if any(macos[44:44 + 1536]):
        raise SystemExit("The stock boot image has a command line of its own")
    images = {"boot_b.img": flash,
              "recovery-ram.img": ram_image(boot, combined, section(recovery, 1) + recovery_config(), RECOVERY_ARGUMENTS),
              "macos-ram.img": macos,
              "charger-ram.img": macos[:44] + CHARGER_ARGUMENTS.ljust(1536, b"\0") + macos[44 + 1536:]}
    opts.output.mkdir(parents=True, exist_ok=True)
    for name, data in images.items():
        (opts.output / name).write_bytes(data)
    (opts.output / "SHA256SUMS").write_text("".join(f"{sha(data)}  {name}\n" for name, data in images.items()))
    (opts.output / "build.json").write_text(json.dumps({
        "stock_boot_sha256": HASHES["boot"], "stock_recovery_sha256": HASHES["recovery"], "firmware_image_sha256": sha(source),
        "firmware_volume_sha256": sha(volume), "kernel_section_sha256": sha(combined), "kernel_section_bytes": len(combined),
        "select_offset": select, "stock_kernel_entry": entry, "images": {name: sha(data) for name, data in images.items()}}, indent=2) + "\n")
    print((opts.output / "SHA256SUMS").read_text(), end="")


if __name__ == "__main__":
    main()
