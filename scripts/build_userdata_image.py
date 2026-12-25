#!/usr/bin/env python3
"""Join boot, root and data into one Android sparse image for `fastboot flash userdata`. Host only.

The kernel cuts the stock userdata partition into the same three ranges (scripts/build_pad_source_storage.py), so the
partition table of the tablet is not changed.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[1]
BLOCK = 4096
USERDATA_FIRST, USERDATA_BLOCKS = 3769068, 120017167
RAW, FILL, SKIP = 0xCAC1, 0xCAC2, 0xCAC3
STEP = 1 << 20
MAX_RAW = 64 << 20
# Old APFS checkpoints in this range could be mistaken for newer ones, so every unused block of it is written as zero.
DATA_ZEROED = (1 << 30) // BLOCK


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def constants():
    text = (ROOT / "package/DirectUfsData.inc").read_text()
    return {name: int(re.search(rf"constexpr uint64_t kPad{name} = (\d+);", text)[1])
            for name in ("BootBlocks", "RootBlocks", "DataLast")}


class Sparse:
    def __init__(self, stream):
        self.stream, self.chunks, self.blocks = stream, 0, 0
        self.kind, self.count, self.start = None, 0, 0
        stream.write(bytes(28))

    def close_chunk(self):
        if self.kind is None:
            return
        size = {RAW: self.count * BLOCK, FILL: 4, SKIP: 0}[self.kind]
        end = self.stream.tell()
        self.stream.seek(self.start)
        self.stream.write(struct.pack("<HHII", self.kind, 0, self.count, 12 + size))
        self.stream.seek(end)
        self.chunks += 1
        self.blocks += self.count
        self.kind, self.count = None, 0

    def add(self, kind, count, data=b""):
        if not count:
            return
        if kind != self.kind or (kind == RAW and (self.count + count) * BLOCK > MAX_RAW):
            self.close_chunk()
            self.kind, self.start = kind, self.stream.tell()
            self.stream.write(bytes(12) + (bytes(4) if kind == FILL else b""))
        self.count += count
        self.stream.write(data)

    def finish(self):
        self.close_chunk()
        self.stream.seek(0)
        self.stream.write(struct.pack("<IHHHHIIII", 0xED26FF3A, 1, 0, 28, 12, BLOCK, self.blocks, self.chunks, 0))


def add_image(sparse, path, blocks, zeroed):
    """Zero blocks below `zeroed` are written as zero. Later holes stay untouched on the device."""
    size = path.stat().st_size
    require(size % BLOCK == 0 and size // BLOCK <= blocks, f"{path} does not fit")
    position = 0
    with path.open("rb") as stream:
        while position < size:
            if position // BLOCK >= zeroed:
                try:
                    found = os.lseek(stream.fileno(), position, os.SEEK_DATA) // BLOCK * BLOCK
                except OSError:
                    found = size
                sparse.add(SKIP, (found - position) // BLOCK)
                position = found
                if position >= size:
                    break
                stream.seek(position)
            chunk = stream.read(min(STEP, size - position))
            # Whole steps only: many tiny chunks would slow the bootloader down.
            if chunk == bytes(len(chunk)):
                sparse.add(FILL, len(chunk) // BLOCK)
            else:
                sparse.add(RAW, len(chunk) // BLOCK, chunk)
            position += len(chunk)
    used = size // BLOCK
    filled = max(0, min(blocks, zeroed) - used)
    sparse.add(FILL, filled)
    sparse.add(SKIP, blocks - used - filled)
    return size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    base = ROOT / "out/ufs-100g"
    parser.add_argument("--boot", type=Path, default=base / "unixnu-boot-graphics-console-trace.fat")
    parser.add_argument("--root", type=Path, default=base / "unixnu-root.img")
    parser.add_argument("--data", type=Path, default=base / "unixnu-data.apfs")
    parser.add_argument("--output", type=Path, default=ROOT / "out/first-boot/userdata.img")
    kept = parser.add_mutually_exclusive_group()
    kept.add_argument("--boot-only", action="store_true",
                      help="Carry only the boot volume. Root and data on the tablet stay as they are")
    kept.add_argument("--keep-data", action="store_true",
                      help="Carry the boot volume and the system (another macOS build). The data on the tablet stays as it is")
    args = parser.parse_args()
    want = constants()
    root_first = USERDATA_FIRST + want["BootBlocks"]
    data_first = root_first + want["RootBlocks"]
    data_blocks = want["DataLast"] - data_first + 1
    require(want["DataLast"] < USERDATA_FIRST + USERDATA_BLOCKS, "the layout exceeds userdata")
    with args.boot.open("rb") as stream:
        require(stream.read(512)[510:] == b"\x55\xaa", "the boot image is not a FAT volume")
    with args.root.open("rb") as stream:
        require(stream.read(8) == b"SHNGROOT", "the root image has no manifest")
    with args.data.open("rb") as stream:
        require(stream.read(36)[32:] == b"NXSB", "the data image is not an APFS container")
    pending = args.output.with_suffix(".pending")
    with pending.open("wb") as stream:
        sparse = Sparse(stream)
        parts = {}
        for name, path, first, blocks, zeroed in (
                ("boot", args.boot, USERDATA_FIRST, want["BootBlocks"], want["BootBlocks"]),
                ("root", args.root, root_first, want["RootBlocks"], want["RootBlocks"]),
                ("data", args.data, data_first, data_blocks, DATA_ZEROED)):
            if args.boot_only and name != "boot" or args.keep_data and name == "data":
                sparse.add(SKIP, blocks)
                continue
            size = add_image(sparse, path, blocks, zeroed)
            parts[name] = dict(source=str(path), source_bytes=size, first_lba=first, blocks=blocks,
                               offset_bytes=(first - USERDATA_FIRST) * BLOCK)
        sparse.finish()
    pending.replace(args.output)
    digest = hashlib.sha256()
    with args.output.open("rb") as stream:
        while block := stream.read(1 << 22):
            digest.update(block)
    report = dict(device="OPD2404", partition="userdata", image=str(args.output), image_sha256=digest.hexdigest(),
                  image_bytes=args.output.stat().st_size, expanded_bytes=sparse.blocks * BLOCK, chunks=sparse.chunks,
                  parts=parts, erases_userdata=not (args.boot_only or args.keep_data), device_writes_performed=False)
    args.output.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
