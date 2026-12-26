#!/usr/bin/env python3
"""Start the firmware many times and count the starts that hang. The tablet must be in fastboot. Nothing is written to its partitions.

The image (scripts/build_ram_boot.py with a carrier of build_pad_firmware_probe.py --ram-payload --boot-loop) does everything up to the
kernel and then restarts into fastboot. A start that does not come back has hung: its screen shows where, for ten minutes.
"""
import argparse
from datetime import datetime
import json
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def in_fastboot(serial):
    try:
        lines = subprocess.run(['fastboot', 'devices'], capture_output=True, text=True, timeout=5).stdout.splitlines()
    except subprocess.TimeoutExpired:
        return False
    return any(line.split()[:1] == [serial] for line in lines)


def wait_for(serial, wanted, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if in_fastboot(serial) == wanted:
            return True
        time.sleep(0.5)
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('--rounds', type=int, default=20)
    parser.add_argument('--limit', type=int, default=75, help='seconds until a start counts as hung')
    parser.add_argument('--linux-between', action='store_true', help='run the stock Linux kernel (pad_reader.py) before every second round')
    parser.add_argument('--log', type=Path, required=True)
    opts = parser.parse_args()
    report = opts.image.with_suffix('.json')
    if not report.is_file() or not json.loads(report.read_text()).get('boot_loop'):
        raise SystemExit('This image starts macOS: build it with a --boot-loop carrier')
    sys.path.insert(0, str(ROOT / 'scripts'))
    from pad_device_identity import bound_serial
    serial = bound_serial('adb')
    if not in_fastboot(serial):
        raise SystemExit('The tablet is not in fastboot')
    opts.log.parent.mkdir(parents=True, exist_ok=True)
    times = []

    def note(text):
        line = f'{datetime.now():%F %T} {text}'
        print(line, flush=True)
        with opts.log.open('a') as stream:
            stream.write(line + '\n')

    note(f'image {opts.image} rounds {opts.rounds}')
    for number in range(1, opts.rounds + 1):
        before = 'firmware'
        if opts.linux_between and number % 2 == 0:
            before = 'linux'
            for command in ('start', 'fastboot'):
                subprocess.run([sys.executable, ROOT / 'scripts/pad_reader.py', command], check=True, capture_output=True, timeout=120)
            if not wait_for(serial, True, 60):
                note(f'round {number}: the stock kernel did not return to fastboot; stopped')
                return 2
        sent = subprocess.run(['fastboot', '-s', serial, 'boot', opts.image], capture_output=True, text=True, timeout=60)
        if sent.returncode:
            note(f'round {number}: fastboot refused the image: {sent.stderr.strip().splitlines()[-1:]}')
            return 2
        begin = time.monotonic()
        if not wait_for(serial, False, 10) or not wait_for(serial, True, opts.limit):
            note(f'round {number}: HUNG (after {before}), no return within {opts.limit} s. {len(times)} good starts before it. Read the screen.')
            return 1
        times.append(time.monotonic() - begin)
        note(f'round {number}: back after {times[-1]:.1f} s (after {before})')
    note(f'{len(times)} of {opts.rounds} starts reached the kernel handoff, {min(times):.1f} to {max(times):.1f} s')
    return 0


if __name__ == '__main__':
    sys.exit(main())
