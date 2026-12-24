#!/usr/bin/env python3
"""Index this tablet's stock UEFI modules for import_pad_firmware.py (host only).

Input is a UEFIExtract dump of the stock uefi image. The section parsing is derived from UniXNU-sheng's
scripts/import-sheng-uefi.py (BSD-2-Clause-Patent). Vendor bytes stay in .cache, outside Git.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct


ROOT = Path(__file__).resolve().parents[1]
TYPES = {"DXE driver": "DXE_DRIVER", "UEFI application": "UEFI_APPLICATION", "DXE core": "DXE_CORE",
         "SEC core": "SEC", "PEI core": "PEI_CORE", "PEI module": "PEIM", "Combined SMM/DXE": "DXE_SMM_DRIVER"}
# Executables come first: caihong.fdf names a module's image <module>-section-00.efi.
SECTIONS = {"PE32 image": ("PE32", "efi"), "TE image": ("TE", "te"),
            "DXE dependency": ("DXE_DEPEX", "depex"), "Raw": ("RAW", "raw")}


def fields(path):
    result = {}
    for line in path.read_text(errors="replace").splitlines():
        if ": " in line:
            key, value = line.split(": ", 1)
            result.setdefault(key, value)
    return result


def order(path):
    match = re.match(r"(\d+) ", path.parent.name)
    return int(match[1]) if match else 0


def module_path(ui, code):
    """The INF path from the build path in the image, or from the UI name."""
    paths = [p.decode().replace("\\", "/") for p in re.findall(rb"[a-zA-Z/\\0-9_\-.]*\.dll\b", code)]
    built = [p.split("/AARCH64/")[-1] for p in paths if "/AARCH64/" in p]
    if built and len(built[0].split("/")) >= 3:
        parts = built[0].split("/")
        return "/".join(parts[:-3]) + f"/{parts[-3]}.inf"
    name = ui.replace(" ", "_")
    return f"{name}/{name.replace('/', '_')}.inf"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True, help="Stock uefi image of this tablet")
    parser.add_argument("--dump", type=Path, required=True, help="UEFIExtract dump of the same image")
    parser.add_argument("--firmware-build", required=True, help="Android build that contains the image")
    parser.add_argument("--slot", required=True, choices=("_a", "_b"))
    args = parser.parse_args()
    image = args.image.read_bytes()
    digest = hashlib.sha256(image).hexdigest()
    output = ROOT / ".cache/firmware/sections"
    if output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True)
    modules = []
    for info in sorted(args.dump.rglob("info.txt")):
        entry = fields(info)
        subtype = entry.get("Subtype")
        if entry.get("Type") != "File" or subtype not in (*TYPES, "Freeform"):
            continue
        parts = []
        for child in sorted(info.parent.glob("*/info.txt"), key=order):
            section, body = fields(child), child.with_name("body.bin")
            if section.get("Type") == "Section" and section.get("Subtype") in SECTIONS and body.is_file():
                parts.append((section["Subtype"], body.read_bytes()))
        parts.sort(key=lambda part: part[0] == "DXE dependency")
        if not parts:
            continue
        ui = entry.get("Text", "")
        code = next((data for kind, data in parts if kind in ("PE32 image", "TE image")), None)
        if subtype != "Freeform" and code is None:
            continue
        if parts[0][0] == "PE32 image":
            at, = struct.unpack_from("<I", code, 0x3C)
            if code[at:at + 4] != b"PE\0\0" or struct.unpack_from("<H", code, at + 4)[0] != 0xAA64:
                raise SystemExit(f"Not an AArch64 image: {ui}")
        directory = f"{len(modules):04d}"
        (output / directory).mkdir()
        records, lines = [], []
        for index, (kind, data) in enumerate(parts):
            name, suffix = SECTIONS[kind]
            filename = f"section-{index:02d}.{suffix}"
            (output / directory / filename).write_bytes(data)
            records.append(dict(type=name, file=f"{directory}/{filename}", bytes=len(data),
                                sha256=hashlib.sha256(data).hexdigest()))
            lines.append(f"  {name}|{filename}|*")
        path = module_path(ui, code) if code is not None else None
        if path:
            (output / directory / "module.inf").write_text(
                "# Generated from this tablet's stock UEFI image. Vendor bytes stay outside Git.\n"
                "[Defines]\n  INF_VERSION = 0x0001001B\n"
                f"  BASE_NAME = {Path(path).stem}\n  FILE_GUID = {entry['File GUID']}\n"
                f"  MODULE_TYPE = {TYPES[subtype]}\n  VERSION_STRING = 1.0\n\n"
                "[Binaries.AARCH64]\n" + "\n".join(lines) + "\n")
        modules.append(dict(module_path=path, ui=ui.replace("\\", "/").replace(" ", "_") if path is None else ui,
                            guid=entry["File GUID"], directory=directory, sections=records))
    (output / "index.json").write_text(json.dumps(dict(
        stock_image_sha256=digest, firmware_build=args.firmware_build, modules=modules), indent=1) + "\n")
    (ROOT / "evidence/stock-firmware.json").write_text(json.dumps(dict(
        device="OPD2404", partition="uefi" + args.slot, android=args.firmware_build,
        sha256=digest, bytes=len(image)), indent=2) + "\n")
    print(f"Indexed {len(modules)} stock firmware files from {digest[:16]}.")


if __name__ == "__main__":
    main()
