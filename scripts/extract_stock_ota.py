#!/usr/bin/env python3
"""Extract partitions of the stock OTA package. Host only; the package is only read.

extract_stock_ota.py ZIP                      list the partitions
extract_stock_ota.py ZIP --output DIR NAME... write DIR/NAME.img, each checked against the SHA-256 in the package
"""
import argparse
import bz2
import hashlib
import lzma
import struct
import zipfile
from pathlib import Path

CHUNK = 1 << 20


def fields(data):
    """The fields of one protobuf message: (number, integer or bytes)."""
    at = 0

    def varint():
        nonlocal at
        value = shift = 0
        while True:
            byte = data[at]
            at += 1
            value |= (byte & 127) << shift
            shift += 7
            if byte < 128:
                return value

    while at < len(data):
        key = varint()
        kind = key & 7
        if kind == 0:
            yield key >> 3, varint()
        elif kind == 2:
            size = varint()
            yield key >> 3, data[at:at + size]
            at += size
        elif kind in (1, 5):
            at += 8 if kind == 1 else 4
        else:
            raise SystemExit(f"unknown wire type {kind}")


def first(message, number, default=None):
    return next((value for key, value in fields(message) if key == number), default)


def decompress(kind, data):
    if kind == 0:
        return data
    if kind == 1:
        return bz2.decompress(data)
    if kind == 8:
        return lzma.decompress(data)
    raise SystemExit(f"operation type {kind} is not supported: this needs a full package")


def extract(payload, base, block, partition, target):
    info = first(partition, 7)
    size, digest = first(info, 1), first(info, 2)
    with target.open("w+b") as out:
        out.truncate(size)
        for operation in (value for key, value in fields(partition) if key == 8):
            kind = first(operation, 1, 0)
            if kind in (6, 7):  # ZERO, DISCARD: the new file is already zero
                continue
            payload.seek(base + first(operation, 2, 0))
            data = payload.read(first(operation, 3, 0))
            expected = first(operation, 8)
            if expected and hashlib.sha256(data).digest() != expected:
                raise SystemExit(f"{target.name}: damaged data in the package")
            data = memoryview(decompress(kind, data))
            for extent in (value for key, value in fields(operation) if key == 6):
                length = first(extent, 2, 0) * block
                out.seek(first(extent, 1, 0) * block)
                out.write(data[:length])
                data = data[length:]
        out.seek(0)
        actual = hashlib.sha256()
        while part := out.read(CHUNK):
            actual.update(part)
    if actual.digest() != digest:
        target.unlink()
        raise SystemExit(f"{target.name}: SHA-256 does not match the package")
    print(f"{actual.hexdigest()}  {target}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("package", type=Path)
    parser.add_argument("names", nargs="*")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.names and not args.output:
        parser.error("--output is needed")
    with zipfile.ZipFile(args.package) as archive, archive.open("payload.bin") as payload:
        magic, version, manifest_size, signature_size = struct.unpack(">4sQQI", payload.read(24))
        if magic != b"CrAU" or version != 2:
            raise SystemExit("not an OTA payload of version 2")
        manifest = payload.read(manifest_size)
        base = 24 + manifest_size + signature_size
        block = first(manifest, 3, 4096)
        partitions = {first(value, 1).decode(): value for key, value in fields(manifest) if key == 13}
        if not args.names:
            for name, value in partitions.items():
                info = first(value, 7)
                print(f"{first(info, 2).hex()}  {first(info, 1):>11}  {name}")
            return
        if missing := set(args.names) - set(partitions):
            raise SystemExit(f"not in the package: {', '.join(sorted(missing))}")
        args.output.mkdir(parents=True, exist_ok=True)
        for name in args.names:
            extract(payload, base, block, partitions[name], args.output / f"{name}.img")


if __name__ == "__main__":
    main()
