#!/usr/bin/env python3
"""Copy the newest saved hardware log over USB while pad_reader.py is running.

Host only, needs libfsapfs-python. Reads through the stock Linux reader, never mounts Data.
An abrupt reset can leave only an older log in the last APFS checkpoint. Check its header.
"""
import argparse
import re
import stat
from functools import lru_cache
from pathlib import Path

import pad_reader
from build_userdata_image import BLOCK, USERDATA_FIRST, USERDATA_BLOCKS, constants

DIRECTORY = "/private/var/log/unixnu-hardware"
MAX_LOG = 7 << 20  # hardware-log.sh stops at 6 MB plus one sample


class DataVolume:
    """Seekable view of the same block range that build_userdata_image.py gives to Data."""

    def __init__(self):
        layout = constants()
        self.first = USERDATA_FIRST + layout["BootBlocks"] + layout["RootBlocks"]
        if not USERDATA_FIRST < self.first <= layout["DataLast"] < USERDATA_FIRST + USERDATA_BLOCKS:
            raise ValueError("Data outside userdata")
        self.blocks = layout["DataLast"] - self.first + 1
        self.size = self.blocks * BLOCK
        self.pos = 0
        self.fetch = lru_cache(maxsize=256)(self._fetch)

    def tell(self):
        return self.pos

    def seek(self, offset, whence=0):
        pos = (0, self.pos, self.size)[whence] + offset
        if not 0 <= pos <= self.size:
            raise OSError("seek outside Data")
        self.pos = pos
        return pos

    def _fetch(self, block):
        if not 0 <= block < self.blocks:
            raise OSError("read outside Data")
        count = min(4, self.blocks - block)
        buf = bytearray()
        pad_reader.run(f"dd if=/dev/sda bs={BLOCK} skip={self.first + block} count={count} 2>/dev/null", buf.extend)
        if len(buf) != BLOCK * count:
            raise OSError("short USB read")
        return bytes(buf)

    def read(self, size):
        if not 0 <= size <= MAX_LOG:
            raise OSError("unexpected APFS request size")
        chunk = 4 * BLOCK
        end = min(self.size, self.pos + size)
        start = self.pos
        if start == end:
            return b""
        buf = b"".join(self.fetch(4 * i) for i in range(start // chunk, (end + chunk - 1) // chunk))
        self.pos = end
        return buf[start % chunk:start % chunk + end - start]


def newest(volume):
    if volume.is_locked():
        raise SystemExit("Data is locked")
    directory = volume.get_file_entry_by_path(DIRECTORY)
    if not directory:
        return None
    # Wall time may go backwards at startup. Each start creates a new file.
    entries = (e for e in directory.sub_file_entries
               if stat.S_ISREG(e.file_mode) and re.fullmatch(r"start-\d{8}-\d{6}\.log", e.name, re.ASCII))
    return max(entries, key=lambda e: e.identifier, default=None)


def copy_log(container, destination):
    if container.number_of_volumes != 1:
        raise SystemExit("Expected one volume in Data")
    entry = newest(container.get_volume(0))
    if entry is None:
        raise SystemExit("No hardware log in the saved APFS checkpoint")
    if not 0 < entry.size <= MAX_LOG:
        raise SystemExit(f"Unexpected hardware log size: {entry.size}")
    data = entry.read(entry.size)
    if len(data) != entry.size or not data.startswith((b"== waiting ", b"== start of the record ")):
        raise SystemExit("Incomplete or unrecognized hardware log")
    destination.mkdir(parents=True, exist_ok=True)
    path = destination / entry.name
    with path.open("xb") as output:
        output.write(data)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    try:
        import pyfsapfs
    except ImportError:
        parser.error("install libfsapfs-python on the host first")
    container = pyfsapfs.open_file_object(DataVolume())
    try:
        print(copy_log(container, args.directory))
    finally:
        container.close()


if __name__ == "__main__":
    main()
