#!/usr/bin/env python3
"""Put the current boot volume into one image for `fastboot boot`. Nothing is written to the tablet's partitions.

The carrier (build_pad_firmware_probe.py --ram-payload) finds the kernel in the ramdisk of the same image. macOS itself still
comes from the root and data areas of userdata, so the image only fits a tablet that already has them.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "sources/UniXNU/scripts"))
from unixnu import ramdisk

FILES = ["kernel.macho" + suffix for suffix in ("", ".trustcache", ".gpuaddon", ".vroot", ".adt")]
FAT_MIB = 192
MAX_RAMDISK = 128 << 20   # half of the region that the firmware keeps for the boot image


def digest(path):
    with open(path, "rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def kernel_section(image):
    data = Path(image).read_bytes()
    size, _, _, header = struct.unpack_from("<4I", data, 8)
    if data[:8] != b"ANDROID!" or struct.unpack_from("<I", data, 40)[0] not in (3, 4):
        raise SystemExit("The carrier is not a version 3 or 4 boot image")
    return data[4096:4096 + size]


def pack(source, output, tool):
    """The format of unixnu.ramdisk.encode, with the chunks compressed in parallel."""
    data = source.read_bytes()
    chunks = [data[at:at + ramdisk.CHUNK] for at in range(0, len(data), ramdisk.CHUNK)]
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        def compress(item):
            index, chunk = item
            plain, packed = Path(folder) / f"{index}.in", Path(folder) / f"{index}.out"
            plain.write_bytes(chunk)
            subprocess.run([tool, "-e", "--uefi", "-q", "-o", packed, plain], check=True, capture_output=True)
            return packed.read_bytes()
        with ThreadPoolExecutor(max(1, os.cpu_count() - 2)) as pool:
            packed = list(pool.map(compress, enumerate(chunks)))
    at, entries, body = ramdisk.HEADER.size + ramdisk.ENTRY.size * len(chunks), [], []
    for chunk in packed:
        entries.append(ramdisk.ENTRY.pack(at, len(chunk)))
        chunk += bytes(-len(chunk) % 8)
        body.append(chunk)
        at += len(chunk)
    output.write_bytes(b"".join([ramdisk.HEADER.pack(ramdisk.MAGIC, len(data), ramdisk.CHUNK, len(chunks)), *entries, *body]))


def strings(value):
    if isinstance(value, str):
        yield value
    elif isinstance(value, (dict, list)):
        for item in value.values() if isinstance(value, dict) else value:
            yield from strings(item)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fat", type=Path, default=ROOT / "out/ufs-100g/unixnu-boot-graphics-console-trace.fat")
    parser.add_argument("--carrier", type=Path, default=ROOT / "out/first-boot/ram-carrier/boot.img")
    parser.add_argument("--output", type=Path, default=ROOT / "out/first-boot/ram-boot.img")
    parser.add_argument("--ramdisk-of", type=Path, metavar="IMAGE", help="take the packed boot volume of this earlier image, unchanged, instead of --fat")
    parser.add_argument("--add-arg", action="append", default=[], metavar="NAME=VALUE", help="a further kernel argument, for a test image only")
    args = parser.parse_args()
    uefi = ROOT / "sources/uefi-caihong"
    if args.ramdisk_of:
        data = args.ramdisk_of.read_bytes()
        size, length, _, header = struct.unpack_from("<4I", data, 8)
        start = 4096 + (size + 4095) // 4096 * 4096
        if data[:8] != b"ANDROID!" or header != 1580 or data[start:start + 8] != ramdisk.MAGIC:
            raise SystemExit("--ramdisk-of needs an image of this script")
        args.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=args.output.parent) as folder:
            folder = Path(folder)
            (folder / "kernel").write_bytes(kernel_section(args.carrier))
            (folder / "ram.packed").write_bytes(data[start:start + length])
            subprocess.run([sys.executable, uefi / "Resources/Scripts/mkbootimg.py", "--header_version", "3", "--kernel", folder / "kernel",
                            "--ramdisk", folder / "ram.packed", "-o", folder / "boot.img"], check=True)
            report = {"image_sha256": digest(folder / "boot.img"), "carrier_sha256": digest(args.carrier),
                      "boot_loop": bool(json.loads(args.carrier.with_suffix(".json").read_text()).get("boot_loop")),
                      "ramdisk_of_sha256": digest(args.ramdisk_of), "ramdisk_bytes": length, "ramdisk_sha256": digest(folder / "ram.packed")}
            os.replace(folder / "boot.img", args.output)
        args.output.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n")
        print(f"{args.output}: sha256 {report['image_sha256']}")
        return
    tool = ramdisk.compressor(uefi, *(ROOT / "out/build").glob("*/*/*/*/tree"))
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as folder:
        folder = Path(folder)
        for name in ("unixnu.toml", *("Payloads/" + name for name in FILES)):
            subprocess.run(["mcopy", "-i", args.fat, "::/EFI/UniXNU/" + name, folder / Path(name).name], env=env, check=True)
        config = (folder / "unixnu.toml").read_text()
        for old, new in (("timeout = 3\n", "timeout = 1\n"), ('title = "OPD2404 macOS"', 'title = "OPD2404 macOS (temporary boot)"')):
            if config.count(old) != 1:
                raise SystemExit(f"Review the changed boot menu file: {old!r}")
            config = config.replace(old, new)
        if args.add_arg:
            line = next(text for text in config.splitlines() if text.startswith('args = "exec-log='))
            longer = " ".join([line.removesuffix('"'), *args.add_arg]) + '"'
            if len(longer) - len('args = ""') >= 1000:
                raise SystemExit("The kernel command line must stay below 1000 bytes")
            config = config.replace(line, longer)
        (folder / "ram.toml").write_text(config)
        fat = folder / "ram.fat"
        subprocess.run(["mformat", "-C", "-F", "-T", str(FAT_MIB * 2048), "-v", "UNIXNURAM", "-N", "53484e48", "-i", fat, "::"],
                       env=env, check=True)
        subprocess.run(["mmd", "-i", fat, "::/EFI", "::/EFI/UniXNU", "::/EFI/UniXNU/Payloads"], env=env, check=True)
        subprocess.run(["mcopy", "-i", fat, folder / "ram.toml", "::/EFI/UniXNU/"], env=env, check=True)
        subprocess.run(["mcopy", "-i", fat, *(folder / name for name in FILES), "::/EFI/UniXNU/Payloads/"], env=env, check=True)
        packed = folder / "ram.packed"
        pack(fat, packed, tool)
        if packed.stat().st_size > MAX_RAMDISK:
            raise SystemExit("The packed boot volume is too large for the boot image region")
        check = folder / "check.fat"
        ramdisk.decode(packed, check, *(ROOT / "out/build").glob("*/*/*/*/tree"))
        if digest(check) != digest(fat):
            raise SystemExit("The packed boot volume does not decode to the same bytes")
        kernel = folder / "kernel"
        kernel.write_bytes(kernel_section(args.carrier))
        pending = folder / "boot.img"
        # Version 3: with 4 the bootloader takes the ramdisk of init_boot instead of this one.
        subprocess.run([sys.executable, uefi / "Resources/Scripts/mkbootimg.py", "--header_version", "3", "--kernel", kernel,
                        "--ramdisk", packed, "-o", pending], check=True)
        entries = tomllib.loads(config)
        report = {"image_sha256": digest(pending), "kernel_args": sorted({v for v in strings(entries) if "exec-log=" in v}), "bytes": pending.stat().st_size, "carrier_sha256": digest(args.carrier),
                  "source_fat_sha256": digest(args.fat), "ramdisk_bytes": packed.stat().st_size,
                  "boot_loop": bool(json.loads(args.carrier.with_suffix(".json").read_text()).get("boot_loop")),
                  "files": {name: digest(folder / name) for name in ("ram.toml", *FILES)}}
        os.replace(pending, args.output)
    args.output.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{args.output}: {report['bytes']} bytes, sha256 {report['image_sha256']}")


if __name__ == "__main__":
    main()
