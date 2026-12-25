#!/usr/bin/env python3
"""Build the documented root-window image on the host; never flash a device."""
import fcntl
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "sources/UniXNU/scripts"))
from unixnu import cli, userdata
from unixnu.config import Context
from pad_device_identity import bound_serial


FIDEDUPERANGE = 0xC0189436
STEP = 16 << 20


def share_blocks(source, target, offset):
    """Let the window at `offset` of `target` use the disk blocks of `source`. The kernel compares the bytes first; no file changes."""
    size, shared = source.stat().st_size // 4096 * 4096, 0
    with source.open("rb") as reader, target.open("rb+") as writer:
        for at in range(0, size, STEP):
            length = min(STEP, size - at)
            request = bytearray(struct.pack("<QQHHIqQQiI", at, length, 1, 0, 0, writer.fileno(), offset + at, 0, 0, 0))
            try:
                fcntl.ioctl(reader, FIDEDUPERANGE, request)
            except OSError:
                return shared  # A file system without shared blocks
            shared += struct.unpack_from("<Q", request, 40)[0]
    return shared


def main():
    args = cli.parser().parse_args(["userdata", "-D", str(ROOT), "--os", "macos-27"])
    ctx = Context(args)
    base = ctx.work
    storage = base / "storage"
    storage.mkdir(exist_ok=True)
    args.object = [f"{name}.vroot={base / 'tree/build' / ('verified-root-' + name) / 'hashes.bin'}"
                   for name in ("OS", "SystemOS", "App")]
    with tempfile.TemporaryDirectory(dir=storage, prefix=".userdata-build-") as directory:
        ctx.work = Path(directory)
        image = userdata.build(ctx)
        report = image.with_suffix(".json")
        result = json.loads(report.read_text())
        for item in result["windows"]:
            if item["sha256"] != ctx.board["root"][item["name"].lower() + "_image_sha256"]:
                raise SystemExit("Written raw root differs from the profile's original image")
        destination = storage / "userdata"
        destination.mkdir(exist_ok=True)
        target = destination / image.name
        # A generic unbound flash command is not an executable installation plan.
        result.pop("flash_command", None)
        result.update(image=str(target.relative_to(ROOT)), device="OPD2404", adb_serial=bound_serial("adb"),
                      installation_authorized=False, device_writes_performed=False,
                      fastboot_serial_verified=False, android_userdata_preserved_so_far=True,
                      installation_effect="Writing this image to userdata would replace Android userdata.")
        # The root image repeats the three images of the IPSW, 16 GiB that a copy-on-write file system can keep once.
        for item in result["windows"]:
            component = next(w["component"] for w in ctx.board["userdata"]["windows"] if w["name"] == item["name"])
            shared = share_blocks(userdata.Ipsw(ctx).disk_image(component), image, item["offset"])
            print(f"{item['name']}: {shared >> 20} MiB shared with the image of the IPSW")
        image.replace(target)
        (destination / report.name).write_text(json.dumps(result, indent=2) + "\n")
        (ROOT / "evidence/userdata-image-build.json").write_text(json.dumps(result, indent=2) + "\n")
    print("Prepared the host root-window image; no installation or physical access performed.")


if __name__ == "__main__":
    main()
