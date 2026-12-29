#!/usr/bin/env python3
"""Mark slot b as started successfully again. The bootloader clears that flag when boot_b is flashed, then allows 7 ordinary starts and stops in fastboot.

  plan          read the partition table of the tablet and show the bytes that would change. Writes nothing
  write --yes   write them: only the flag of boot_b and the checksums, in both copies of the table. ASK THE OWNER FIRST

The tablet must run the small Linux system of scripts/pad_reader.py ("start"). The change is the one of the stock firmware: update_slot_attribute in
vendor/lib64/libboot_control_qti.so (0x11040) sets bit 0x40 of byte 0x36 of the entry in both copies, then renews the checksums.
"""
import argparse, runpy, socket, struct, sys, time, zlib
from hashlib import sha256
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BLOCK, COUNT, ENTRY = 4096, 96, 128
TABLE = COUNT * ENTRY // BLOCK
FLAG, SUCCESSFUL, UNBOOTABLE, ACTIVE = 0x36, 0x40, 0x80, 0x04
# Attributes differ after every start; everything else in the table must be as in the backup.
BACKUP = ROOT.parent / 'inputs/backup/opd2404-stock/sde.img'


class Refused(SystemExit):
    pass


def name(entry):
    return entry[56:128].decode('utf-16le').rstrip('\0')


def table(read, header):
    """The checked header block and entries whose header is in block HEADER; read(first, count) returns blocks."""
    block = read(header, 1)
    size, crc = struct.unpack_from('<II', block, 12)
    mine, other = struct.unpack_from('<2Q', block, 24)
    first, count, entry, entries_crc = struct.unpack_from('<QIII', block, 72)
    if block[:8] != b'EFI PART' or size != 92 or mine != header or (count, entry) != (COUNT, ENTRY):
        raise Refused(f'Block {header} is not the partition table header this was written for')
    if zlib.crc32(block[:16] + bytes(4) + block[20:size]) != crc:
        raise Refused(f'Wrong checksum of the header in block {header}')
    entries = read(first, TABLE)
    if zlib.crc32(entries) != entries_crc:
        # The bootloader leaves the second copy like this after it flashed boot (HANDOFF.md); the next start repairs it from the first.
        raise Refused(f'Wrong checksum of the entries of block {header}' + ('' if header == 1 else
                      '. Directly after flashing boot_b: "pad_reader.py fastboot", then "pad_reader.py start", and try again'))
    return block, first, other, entries


def layout(entries):
    return [entries[i:i + 48] + entries[i + 56:i + ENTRY] for i in range(0, len(entries), ENTRY)]


def change(read, blocks, stock):
    """The blocks to write as [(number, old, new)], the backup copy of the table first. Raises Refused for anything unexpected."""
    primary, backup = table(read, 1), table(read, blocks - 1)
    if primary[2] != blocks - 1 or backup[2] != 1 or primary[3] != backup[3]:
        raise Refused('The two copies of the partition table differ')
    if layout(primary[3]) != layout(stock):
        raise Refused('The partitions differ from the backup of this tablet')
    found = [i for i in range(COUNT) if name(primary[3][i * ENTRY:(i + 1) * ENTRY]) == 'boot_b']
    if len(found) != 1:
        raise Refused('There is not exactly one boot_b')
    at = found[0] * ENTRY + FLAG
    flags = primary[3][at]
    if flags & SUCCESSFUL:
        raise Refused('boot_b is already marked as successful, nothing to do')
    if flags & UNBOOTABLE or not flags & ACTIVE:
        raise Refused(f'boot_b is not the active, bootable slot (flags {flags:02x}): first "fastboot set_active b"')
    writes = []
    for header, first, _, entries in (backup, primary):
        new = bytearray(entries)
        new[at] |= SUCCESSFUL
        part = at // BLOCK * BLOCK
        fresh = bytearray(header)
        struct.pack_into('<I', fresh, 88, zlib.crc32(new))
        struct.pack_into('<I', fresh, 16, 0)
        struct.pack_into('<I', fresh, 16, zlib.crc32(fresh[:92]))
        number = struct.unpack_from('<Q', header, 24)[0]
        writes += [(first + at // BLOCK, entries[part:part + BLOCK], bytes(new[part:part + BLOCK])), (number, header, bytes(fresh))]
    return writes


def script(disk, writes):
    """The shell command for the tablet; its input is the new blocks one after the other. The disk is writable only while it runs."""
    data = b''.join(new for _, _, new in writes)
    old = ' && '.join(f'[ "$(dd if={disk} bs={BLOCK} skip={n} count=1 2>/dev/null | sha256sum)" = "{sha256(before).hexdigest()}  -" ]' for n, before, _ in writes)
    put = ' && '.join(f'dd if=/tmp/new of={disk} bs={BLOCK} skip={i} seek={n} count=1 conv=notrunc,fsync 2>/dev/null' for i, (n, _, _) in enumerate(writes))
    return (f'cat > /tmp/new; [ "$(sha256sum < /tmp/new)" = "{sha256(data).hexdigest()}  -" ] && {old} || {{ echo REFUSED; exit; }}; '
            f'blockdev --setrw {disk}; {put} && echo WRITTEN || echo FAILED; sync; blockdev --setro {disk}; '
            f'blockdev --flushbufs {disk}; echo 3 > /proc/sys/vm/drop_caches; echo "read-only: $(blockdev --getro {disk})"'), data


def tablet(connect, command, data=b''):
    link = connect()
    if link is None:
        raise SystemExit('The tablet does not run the reader: scripts/pad_reader.py start')
    link.settimeout(30)
    link.sendall(command.encode() + b'\n' + data)
    link.shutdown(socket.SHUT_WR)
    out = bytearray()
    while part := link.recv(1 << 20):
        out += part
    link.close()
    return bytes(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('plan', 'write'))
    parser.add_argument('--yes', action='store_true', help='The owner has agreed to this write')
    opts = parser.parse_args()
    if opts.action == 'write' and not opts.yes:
        raise SystemExit('write changes the partition table: ask the owner, then add --yes')
    connect = runpy.run_path(str(ROOT / 'scripts/pad_reader.py'))['connect']
    ask = lambda command, data=b'': tablet(connect, command, data)
    with BACKUP.open('rb') as f:
        size = f.seek(0, 2)
        f.seek(2 * BLOCK)
        stock = f.read(TABLE * BLOCK)
    # The disk is found by its boot_b, not by its letter.
    found = ask('for p in /sys/class/block/*/partition; do d=${p%/partition}; grep -q "^PARTNAME=boot_b$" $d/uevent && '
                'e=$(readlink -f $d/..) && echo "${e##*/} $(cat $e/size) $(cat $e/queue/logical_block_size) $(cat $e/ro)"; done').decode().split()
    if len(found) != 4 or found[1:] != [str(size // 512), str(BLOCK), '1']:
        raise SystemExit(f'Unexpected disk: {found}')
    disk, blocks = f'/dev/{found[0]}', size // BLOCK

    def read(first, count):
        data = ask(f'dd if={disk} bs={BLOCK} skip={first} count={count} 2>/dev/null')
        if len(data) != count * BLOCK:
            raise SystemExit(f'Read {len(data)} bytes instead of {count} blocks')
        return data

    writes = change(read, blocks, stock)
    for number, old, new in writes:
        for i in (i for i in range(BLOCK) if old[i] != new[i]):
            print(f'{disk} block {number} byte {i:#x}: {old[i]:02x} -> {new[i]:02x}')
    if opts.action == 'plan':
        print('Nothing was written')
        return
    keep = ROOT / 'out/slot-success' / time.strftime('%Y%m%d-%H%M%S')
    keep.mkdir(parents=True)
    for number, old, _ in writes:
        (keep / f'block-{number}.bin').write_bytes(old)
    print(f'The old blocks are in {keep}')
    command, data = script(disk, writes)
    print(ask(command, data).decode().strip())
    for number, _, new in writes:
        if read(number, 1) != new:
            raise SystemExit(f'Block {number} is not as written: do not restart, write the old blocks back')
    table(read, 1), table(read, blocks - 1)
    print('Both copies read back as intended')


if __name__ == '__main__':
    main()
