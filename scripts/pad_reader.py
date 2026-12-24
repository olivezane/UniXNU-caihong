#!/usr/bin/env python3
"""Read the tablet's storage from the computer: the stock Linux kernel, started with "fastboot boot", offers a shell over USB.

  build            make out/pad-reader/boot.img from this tablet's stock boot_b and vendor_boot_b (vendor files: never commit them)
  start            send it to the tablet, which must be in fastboot, and wait for the connection
  run COMMAND      run a shell command on the tablet; every disk there is read-only
  trace DIRECTORY  copy the kernel's boot trace and split it into text files
  fastboot         restart the tablet into fastboot
"""
import argparse, json, os, re, shutil, socket, struct, subprocess, sys, tempfile, time
from hashlib import sha256
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STOCK = ROOT.parent / 'inputs/firmware/stock'
OUT = ROOT / 'out/pad-reader'
ADDRESSES = ('192.168.77.1', 'fe80::50:41ff:fe44:1')
HOST_MAC = '02:50:41:44:00:02'
USERDATA_FIRST, BOOT_BLOCKS, TRACE_BLOCKS = 3769068, 262144, 256
# dispcc and camcc stay: the memory bus driver waits for the votes of the display and the camera.
# Not needed to read the storage, and some act on their own: the "phoenix" boot monitor restarts a system that does not reach Android.
SKIP = re.compile(r'^(oplus_bsp_(dfr|tp|uff|tri|hybrid|zst|zsm|lz4k|uxmem|ist|mxm|kpie|kswapd|kshrink|midas|memleak|proactive|dynamic|fg_|level|file|'
                  r'sigkill|task_load|synaptics|waker)|oplus_(network|connectivity|sensor|sys_|hbp|haptic|nfc|camera|storage_log|uprobe|file_record|'
                  r'trackpoint|exit|icc|ipa|patch|standby|vip|wifi|freqqos|rpmh_stat|power_hook|secure|ak09970|ft36|mdm|subsys|wireless_pen)|'
                  r'coresight|stm_|snd-|msm_drm|msm_ext|msm-mmrm|msm_hw_fence|sync_fence|haptic|si_haptic|aw8697|qcom-hv-haptics|tms_|lt9611|drm_|leds-|'
                  r'gpucc|videocc|.*-(cliffs|volcano|crow)\.ko|debugcc|hung_task_enh|core_hang|qcom_enhance_watchdog|qcom_spss|'
                  r'qcom_glink_spss|mem-offline|mhi|qrtr-mhi|pci-msm|pcie-pdc|dmesg_dumper|smcinvoke|qseecom|thermal_pa|horae|inte\.ko|mtk_wdt|gpu_dump|'
                  r'health_monitor|rdbg|olc|qcom_logbuf|bootloader_log|cdt_integrity|cpufreq_uag|memlat|bwmon|mpam|msm_performance|qcom_edac|icc-test|'
                  r'.*debug\.ko$|max31760|glink_pkt|cdsprm|adsp_sleepmon|msm_sysstats|tango32|slim|sg\.ko)')


def pages(size):
    return (size + 4095) & ~4095


def module_order(cpio, directory):
    subprocess.run(['cpio', '-idm', '--quiet', '--no-absolute-filenames', 'lib/modules/*'], input=cpio, cwd=directory, check=True)
    base = directory / 'lib/modules'
    name = lambda path: path.rsplit('/', 1)[-1]
    needs = {name(a): [name(x) for x in b.split()] for a, _, b in (l.partition(':') for l in (base / 'modules.dep').read_text().splitlines())}
    order = []
    def add(module):
        if module not in order:
            for need in needs.get(module, []):
                add(need)
            order.append(module)
    for module in (base / 'modules.load.recovery').read_text().split():
        if not SKIP.match(module):
            add(module)
    for module in order:
        if not (base / module).is_file():
            raise SystemExit(f'{module} is not in vendor_boot_b')
    for module in 'ufs_qcom dwc3-msm dispcc-pineapple camcc-pineapple nvmem_qcom-spmi-sdam qcom-reboot-reason'.split():
        if module + '.ko' not in order:
            raise SystemExit(f'{module} is missing from the driver list')
    if any('phoenix' in module for module in order):
        raise SystemExit('The boot monitor must stay out')
    return order


def build(opts):
    boot = (STOCK / 'boot_b.img').read_bytes()
    size, = struct.unpack_from('<I', boot, 8)
    kernel = bytearray(boot[4096:4096 + size])
    # Name our program in the command line that is built into the kernel, so that no other ramdisk can start Android's init.
    old = b'kasan.page_alloc.sample=10'
    if kernel.count(old) != 2:
        raise SystemExit('The stock kernel differs from the one this was written for')
    kernel = kernel.replace(old, b'rdinit=/pad-reader-init'.ljust(len(old)))
    vendor = (STOCK / 'vendor_boot_b.img').read_bytes()
    page, = struct.unpack_from('<I', vendor, 12)
    length, = struct.unpack_from('<I', vendor, 24)
    header, = struct.unpack_from('<I', vendor, 2096)
    start = (header + page - 1) // page * page
    unpack = subprocess.run(['lz4', '-dc'], input=vendor[start:start + length], capture_output=True)
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        order = module_order(unpack.stdout, directory)
        tree = directory / 'tree'
        (tree / 'reader').mkdir(parents=True)
        (tree / 'reader/modules').write_text('\n'.join(order) + '\n')
        subprocess.run([opts.ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang', '-static', '-Os', '-s', '-Wall', '-Wextra',
                        '-Werror', ROOT / 'scripts/pad_reader/init.c', '-o', tree / 'pad-reader-init'], check=True)
        shutil.copy(opts.busybox, tree / 'busybox')
        (tree / 'busybox').chmod(0o755)
        if opts.watch:
            shutil.copy(opts.watch, tree / 'reader/watch')
            (tree / 'reader/watch-from').write_text(f'{opts.watch_from}\n')
        files = '\n'.join(sorted(str(p.relative_to(tree)) for p in tree.rglob('*')))
        cpio = subprocess.run(['cpio', '-o', '--quiet', '-H', 'newc', '-R', '0:0'], input=files.encode(), cwd=tree, capture_output=True, check=True).stdout
    ramdisk = subprocess.run(['lz4', '-l', '-9', '-c'], input=cpio, capture_output=True, check=True).stdout
    # Version 3: for version 4 this tablet's bootloader replaces our ramdisk with the one in its init_boot partition.
    image = struct.pack('<8s4I16xI1536s', b'ANDROID!', len(kernel), len(ramdisk), struct.unpack_from('<I', boot, 16)[0], 1580, 3, b'')
    data = image.ljust(4096, b'\0') + kernel.ljust(pages(len(kernel)), b'\0') + ramdisk.ljust(pages(len(ramdisk)), b'\0')
    (OUT / 'boot.img').write_bytes(data)
    (OUT / 'boot.json').write_text(json.dumps({'image_sha256': sha256(data).hexdigest(), 'modules': len(order), 'stock_boot_sha256': sha256(boot).hexdigest()}) + '\n')
    print(f'{OUT / "boot.img"}: {len(data)} bytes, {len(order)} drivers, ramdisk {len(ramdisk)} bytes')


def connect(timeout=3):
    names = [n for n in os.listdir('/sys/class/net') if Path(f'/sys/class/net/{n}/address').read_text().strip() == HOST_MAC]
    for address in ADDRESSES if names else ():
        link = socket.socket(socket.AF_INET if '.' in address else socket.AF_INET6, socket.SOCK_STREAM)
        try:
            target = (address, 2323) if '.' in address else (address, 2323, 0, socket.if_nametoindex(names[0]))
            link.settimeout(timeout)
            link.connect(target)
            link.settimeout(None)
            return link
        except OSError:
            link.close()
    return None


def run(command, sink):
    link = connect()
    if link is None:
        raise SystemExit('The tablet does not run the reader')
    link.sendall(command.replace('\n', '; ').encode() + b'\n')
    link.shutdown(socket.SHUT_WR)
    count = 0
    while data := link.recv(1 << 20):
        sink(data)
        count += len(data)
    return count


def fastboot_on_usb():
    for device in Path('/sys/bus/usb/devices').glob('*/product'):
        try:
            if device.read_text().strip() == 'Android' and (device.parent / 'idProduct').read_text().strip() == 'd00d':
                return True
        except OSError:
            pass
    return False


def start(opts):
    image = OUT / 'boot.img'
    if sha256(image.read_bytes()).hexdigest() != json.loads((OUT / 'boot.json').read_text())['image_sha256']:
        raise SystemExit('boot.img does not match its record')
    known = (ROOT / 'device.json').read_text()
    end = time.monotonic() + opts.wait
    while True:
        found = [l.split()[0] for l in subprocess.run(['fastboot', 'devices'], capture_output=True, text=True).stdout.splitlines() if l.strip()]
        if found or time.monotonic() > end:
            break
        time.sleep(1)
    if len(found) != 1 or found[0] not in known:
        raise SystemExit('The tablet is not in fastboot')
    result = subprocess.run(['fastboot', '-s', found[0], 'boot', image], capture_output=True, text=True)
    print(time.strftime('%H:%M:%S'), (result.stdout + result.stderr).replace(found[0], '<serial>').strip(), flush=True)
    if result.returncode:
        raise SystemExit(1)
    begin = time.monotonic()
    gone = False
    while time.monotonic() < begin + 180:
        if link := connect():
            link.close()
            print(time.strftime('%H:%M:%S'), 'connected', flush=True)
            return
        there = fastboot_on_usb()
        gone |= not there
        if gone and there:
            # init.c waits 3 seconds for each step that worked, see usbProgress()
            raise SystemExit(f'No USB connection. The tablet returned to fastboot after {time.monotonic() - begin:.1f} seconds')
        time.sleep(0.2)
    raise SystemExit('No connection within 180 seconds')


def trace(opts):
    opts.directory.mkdir(parents=True, exist_ok=True)
    data = bytearray()
    first = USERDATA_FIRST + BOOT_BLOCKS - TRACE_BLOCKS
    run(f'dd if=/dev/sda bs=4096 skip={first} count={TRACE_BLOCKS} 2>/dev/null', data.extend)
    if len(data) != TRACE_BLOCKS * 4096 or data[:8] != b'PADBTINI':
        raise SystemExit(f'Unexpected trace area: {len(data)} bytes, {bytes(data[:8])!r}')
    (opts.directory / 'trace.bin').write_bytes(data)
    text = []
    for sector in range(1, TRACE_BLOCKS):
        record = data[sector * 4096:(sector + 1) * 4096]
        magic, token, sequence, _, stage, step = struct.unpack_from('<8sQIIII', record)
        if magic.startswith(b'PADBT') and magic[5:7] != b'FB' and token == struct.unpack_from('<Q', data, 8)[0]:
            body = bytes(record[32:]).rstrip(b'\0').decode('utf-8', 'replace')
            # Sectors 208 to 253 are a ring with the latest samples (PadUfsBootTrace.inc).
            order = 208 + sequence if 208 <= sector < 254 else sector if sector < 208 else 1 << 40
            text.append((order, f'##### {magic.decode()} sector {sector} sequence {sequence} display {stage} ufs {step}\n{body}\n'))
    (opts.directory / 'trace.txt').write_text('\n'.join(body for _, body in sorted(text)))
    print(f'{len(text)} records in {opts.directory / "trace.txt"}')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='action', required=True)
    p = sub.add_parser('build')
    p.add_argument('--ndk', type=Path, required=True)
    p.add_argument('--busybox', type=Path, required=True, help='Static aarch64 busybox')
    p.add_argument('--watch', type=Path, help='Device-tree nodes, one a line: without USB, report the first that has no driver')
    p.add_argument('--watch-from', type=int, default=0, help='Lines to pass over')
    sub.add_parser('start').add_argument('--wait', type=int, default=0, help='Seconds to wait for fastboot')
    sub.add_parser('run').add_argument('command')
    sub.add_parser('trace').add_argument('directory', type=Path)
    sub.add_parser('fastboot')
    opts = parser.parse_args()
    def show(data):
        sys.stdout.buffer.write(data)
        sys.stdout.buffer.flush()
    {'build': build, 'start': start, 'trace': trace, 'run': lambda o: run(o.command, show), 'fastboot': lambda o: run('fastboot', show)}[opts.action](opts)


if __name__ == '__main__':
    main()
