#!/usr/bin/env python3
"""Derive the ABI fixtures for macOS 27.3.1 (26C91) from those of 27.3 (26C62).

Apple ships the same kernel in both: only the UUID and build paths in the property lists differ. This is checked here, for every segment
that holds code, tables or symbols, before the fixtures are taken over with the hash of the new kernelcache.
"""
import hashlib
import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1]
OLD, NEW = "26C62", "26C91"
TEXT_ONLY = {"__TEXT", "__PRELINK_INFO"}  # The header with the UUID; the property lists


def segments(data):
    at = 32
    for _ in range(struct.unpack_from("<I", data, 16)[0]):
        command, length = struct.unpack_from("<II", data, at)
        if command == 0x19:
            name = data[at + 8:at + 24].rstrip(b"\0").decode()
            address, _, offset, size = struct.unpack_from("<4Q", data, at + 24)
            yield name, address, offset, size
        at += length


def main():
    old, new = ((ROOT / f"out/build/ipsw/{build}/kernelcache.decompressed").read_bytes() for build in (OLD, NEW))
    if list(segments(old)) != list(segments(new)):
        raise SystemExit("The two kernelcaches differ in their layout")
    for name, _, offset, size in segments(old):
        if name not in TEXT_ONLY and old[offset:offset + size] != new[offset:offset + size]:
            raise SystemExit(f"The two kernelcaches differ in {name}: verify each fixture as gen_pad_26c62_abi.py does")
    _, _, offset, size = next(item for item in segments(old) if item[0] == "__TEXT")
    if old[offset:offset + 0x28] + old[offset + 0x38:offset + size] != new[offset:offset + 0x28] + new[offset + 0x38:offset + size]:
        raise SystemExit("The header differs in more than the UUID")
    hashes = [hashlib.sha256(data).hexdigest() for data in (old, new)]
    target = ROOT / f"scripts/abi-{NEW}"
    target.mkdir(exist_ok=True)
    for path in sorted((ROOT / f"scripts/abi-{OLD}").glob("*.json")):
        text = path.read_text()
        if json.loads(text)["kernelcache_sha256"] != hashes[0]:
            raise SystemExit(f"{path.name} belongs to another kernelcache")
        for before, after in ((hashes[0], hashes[1]), (hashes[0][:16], hashes[1][:16]), (OLD, NEW)):
            text = text.replace(before, after)
        (target / path.name.replace(OLD, NEW)).write_text(text)
        print(f"  [OK] {path.name.replace(OLD, NEW)}")


if __name__ == "__main__":
    main()
