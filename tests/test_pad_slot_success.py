"""scripts/pad_slot_success.py: the flag and the checksums are all that changes, and an unexpected table is refused. Runs on a made-up disk and, where
it exists, on the partition table backup of the tablet; the shell command for the tablet runs here against a file."""
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
T = runpy.run_path(str(ROOT / 'scripts/pad_slot_success.py'))
B, FRESH = 4096, 0x3f  # after flashing: priority 3, active, 7 tries


def seal(disk):
    blocks = len(disk) // B
    for header, first in ((1, 2), (blocks - 1, blocks - 5)):
        h = bytearray(92)
        struct.pack_into('<8s4I4Q', h, 0, b'EFI PART', 0x10000, 92, 0, 0, header, blocks - header, 6, blocks - 6)
        struct.pack_into('<QIII', h, 72, first, 96, 128, zlib.crc32(disk[first * B:(first + 3) * B]))
        struct.pack_into('<I', h, 16, zlib.crc32(h))
        disk[header * B:header * B + 92] = h
    return disk


def made_up(flags=FRESH, blocks=64):
    disk = bytearray(blocks * B)
    for first in (2, blocks - 5):
        for i in range(96):
            title = {9: 'boot_a', 47: 'boot_b'}.get(i, f'part{i}')
            disk[first * B + i * 128:first * B + (i + 1) * 128] = struct.pack('<16s16s3Q72s', b'T' * 16, bytes([i]) * 16, 10 + i, 10 + i,
                                                                          (flags if i == 47 else 0xfb) << 48, title.encode('utf-16le'))
    return seal(disk)


def change(disk, stock=None):
    read = lambda first, count: bytes(disk[first * B:(first + count) * B])
    return T['change'](read, len(disk) // B, stock or bytes(disk[2 * B:5 * B]))


class SlotSuccess(unittest.TestCase):
    def check(self, disk, stock=None):
        after = bytearray(disk)
        writes = change(disk, stock)
        for number, old, new in writes:
            self.assertEqual(disk[number * B:(number + 1) * B], old)
            after[number * B:(number + 1) * B] = new
        blocks = len(disk) // B
        self.assertEqual([n for n, _, _ in writes], [blocks - 4, blocks - 1, 3, 1])  # the backup copy is complete before the first one is touched
        changed = {i for i in range(len(disk)) if disk[i] != after[i]} if len(disk) < 1 << 20 else {n * B + i for n, o, w in writes for i in range(B) if o[i] != w[i]}
        entry = 47 * 128 + 0x36
        flags = {2 * B + entry, (blocks - 5) * B + entry}
        sums = {h * B + o + i for h in (1, blocks - 1) for o in (16, 88) for i in range(4)}
        self.assertTrue(flags <= changed <= flags | sums)
        self.assertEqual(after[2 * B + entry], disk[2 * B + entry] | 0x40)
        read = lambda first, count: bytes(after[first * B:(first + count) * B])
        T['table'](read, 1), T['table'](read, blocks - 1)
        return writes, after

    def test_only_the_flag_and_the_checksums(self):
        for flags in (FRESH, 0x37, 0x0f):
            self.check(made_up(flags))

    def test_refused(self):
        good = made_up()
        broken = {'already': made_up(0x7f), 'unbootable': made_up(0xbf), 'not active': made_up(0x3b)}
        for title, at in (('header', B + 40), ('entries', 2 * B + 5), ('backup header', 63 * B + 40), ('backup entries', 59 * B + 5)):
            broken[title] = bytearray(good)
            broken[title][at] ^= 1
        two = bytearray(good)
        two[59 * B + 0x36] ^= 1  # copies valid, but not the same
        broken['copies differ'] = seal(two)
        for title, disk in broken.items():
            with self.subTest(title), self.assertRaises(T['Refused']):
                change(disk)
        with self.assertRaises(T['Refused']):  # another partition layout than the backup
            change(good, bytes(good[2 * B:2 * B + 32]) + b'\xff' + bytes(good[2 * B + 33:5 * B]))

    def test_shell_command(self):
        disk = made_up()
        writes, after = self.check(disk)
        with tempfile.TemporaryDirectory() as directory:
            file, tools = Path(directory, 'disk'), Path(directory, 'bin')
            tools.mkdir()
            (tools / 'blockdev').write_text(f'#!/bin/sh\necho "$1" >> {directory}/log\n')
            (tools / 'blockdev').chmod(0o755)
            command, data = T['script'](str(file), writes)
            self.assertLess(len(command), 8000)  # one line of the reader
            self.assertNotIn('\n', command)
            command = command.replace('/tmp/new', f'{directory}/new').replace('/proc/sys/vm/drop_caches', '/dev/null')
            go = lambda sent: subprocess.run(['sh', '-c', command], input=sent, env={'PATH': f'{tools}:/usr/bin:/bin'}, capture_output=True).stdout.decode()
            file.write_bytes(disk)
            self.assertIn('REFUSED', go(data[:-1]))  # cut short on the way
            self.assertEqual(file.read_bytes(), disk)
            self.assertFalse(Path(directory, 'log').exists())  # never made writable
            self.assertIn('WRITTEN', go(data))
            self.assertEqual(file.read_bytes(), after)
            self.assertEqual(Path(directory, 'log').read_text().split()[:2], ['--setrw', '--setro'])
            self.assertIn('REFUSED', go(data))  # the disk is no longer the one that was read

    @unittest.skipUnless(T['BACKUP'].is_file(), 'needs the backup of the tablet')
    def test_backup_of_the_tablet(self):
        with T['BACKUP'].open('rb') as f:
            size = f.seek(0, 2)
            def read(first, count):
                f.seek(first * B)
                return f.read(count * B)
            blocks, stock = size // B, read(2, 3)
            with self.assertRaises(T['Refused']):  # there it is still marked
                T['change'](read, blocks, stock)
            fresh = bytearray(stock)
            fresh[47 * 128 + 0x36] = 0x37
            seen = {}
            for header, first in ((1, 2), (blocks - 1, blocks - 5)):
                h = bytearray(read(header, 1))
                struct.pack_into('<I', h, 88, zlib.crc32(fresh))
                struct.pack_into('<I', h, 16, 0)
                struct.pack_into('<I', h, 16, zlib.crc32(h[:92]))
                seen[header] = bytes(h)
                seen.update({first + i: bytes(fresh[i * B:(i + 1) * B]) for i in range(3)})
            writes = T['change'](lambda first, count: b''.join(seen[first + i] for i in range(count)), blocks, stock)
            # Marked again, the table is byte for byte the one of the backup.
            self.assertEqual({n: new for n, _, new in writes}, {n: read(n, 1) for n, _, _ in writes})


if __name__ == '__main__':
    unittest.main()
