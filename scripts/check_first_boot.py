#!/usr/bin/env python3
"""Check the images of scripts/build_first_boot.sh before they go to the tablet. Host only; prints one line for each check.

usage: check_first_boot.py [DIRECTORY]    DIRECTORY holds ram-boot.img and userdata-boot.img (default: out/first-boot)
"""
import glob
import hashlib
import json
from pathlib import Path
import re
import runpy
import struct
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "sources/UniXNU/scripts"), str(ROOT / "scripts")]
from pad_adt_identity import (
    _walk_adt, derived_wifi_mac, load_apple_identity, v3_nvram_variables, NVRAM_APPLE_GUID,
)
from unixnu import ramdisk

NAMES = ("ram.toml", "kernel.macho", "kernel.macho.trustcache", "kernel.macho.gpuaddon", "kernel.macho.vroot", "kernel.macho.adt")
VIDEO_FIRMWARE = "2e65c42b2d5f0ee8"  # vpu33_4v.mbn of this tablet
good = True


def check(name, value, detail=""):
    global good
    good &= bool(value)
    print("ok  " if value else "BAD ", name, detail)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def read(fat, name):
    path = name if name.endswith(".toml") else "Payloads/" + name
    return subprocess.run(["/usr/bin/mcopy", "-i", fat, "::/EFI/UniXNU/" + path, "-"], capture_output=True, check=True,
                          env={"MTOOLS_SKIP_CHECK": "1", "PATH": "/usr/bin:/bin"}).stdout


def main():
    images = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "out/first-boot"
    board = tomllib.loads((ROOT / "board.toml").read_text())
    build, volumes = board["ipsw"]["build"], board["root"]
    with tempfile.TemporaryDirectory(dir=ROOT / "out") as directory:
        work = Path(directory)
        image = (images / "ram-boot.img").read_bytes()
        kernel_size, ramdisk_size = struct.unpack_from("<2I", image, 8)
        start = 4096 + (kernel_size + 4095) // 4096 * 4096
        (work / "packed").write_bytes(image[start:start + ramdisk_size])
        ramdisk.decode(work / "packed", work / "fat", *(Path(p) for p in glob.glob(str(ROOT / "out/build/*/*/*/*/tree"))))
        ram = {name: read(work / "fat", name) for name in NAMES}
        subprocess.run(["simg2img", images / "userdata-boot.img", work / "raw"], check=True)
        for name in NAMES[1:5]:
            check(f"{name} is the same in userdata-boot.img", read(work / "raw", name) == ram[name], sha(ram[name])[:12])
        (work / "addon").write_bytes(ram["kernel.macho.gpuaddon"])
        files = {name: data for name, _, data in runpy.run_path(str(ROOT / "sources/UniXNU/scripts/addon-add-dir.py"))["read"](work / "addon")}
    arguments = re.search(rb'args = "(.*)"', ram["ram.toml"])[1].decode()
    check("kernel arguments", len(arguments) < 1000 and {"deep-sleep=0", "opd2404-pencil=0", "acm_fastsim=1", "aks=1"} <= set(arguments.split()),
          f"{len(arguments)} bytes")

    # The kernel accepts only the system it was signed for, so the boot volume and the system on the tablet must be of one build.
    adt = bytearray(ram["kernel.macho.adt"])
    nodes = {}
    _walk_adt(adt, 0, (), nodes)
    properties = nodes[("chosen",)][3]
    offset, length = properties["boot-uuid"]
    uuid = ram["kernel.macho.adt"][offset:offset + length].rstrip(b"\0").decode()
    check(f"starts the system volume of {build}", uuid == volumes["os_volume_uuid"], uuid)
    identities = {}
    for path in ((), ("chosen",), ("product",)):
        identities[path] = nodes[path][3]

    def adt_value(node, key):
        at, size = identities[node][key]
        return bytes(adt[at:at + size])

    identity = load_apple_identity()
    check("Apple model identity",
          adt_value((), "model") == b"Mac17,11\0"
          and adt_value((), "target-type") == b"K114c\0"
          and adt_value((), "target-sub-type") == b"K114cAP\0"
          and adt_value((), "compatible").split(b"\0", 1)[0] == b"K114cAP",
          adt_value((), "model").rstrip(b"\0").decode())
    check("display without a camera area", not any(adt_value(("product",), "artwork-device-subtype"))
          and not any(adt_value(("product",), "partially-occluded-display")))
    check("Apple serial and MLB",
          adt_value((), "serial-number") == identity["serial"].encode() + b"\0"
          and adt_value((), "mlb-serial-number") == identity["mlb"].encode() + b"\0"
          and len(identity["serial"]) == 10 and len(identity["mlb"]) == 17)
    bank = adt_value(("chosen",), "nvram-proxy-data")
    variables = v3_nvram_variables(bank)
    check("NVRAM MLB and ROM",
          variables.get((NVRAM_APPLE_GUID, "MLB")) == identity["mlb"].encode()
          and variables.get((NVRAM_APPLE_GUID, "ROM")) == derived_wifi_mac(adt)
          and struct.unpack_from("<I", adt_value(("chosen",), "nvram-bank-size"))[0] == len(bank)
          and struct.unpack_from("<I", adt_value(("chosen",), "nvram-raw"))[0] == 0)
    policies = ROOT / f"out/build/opd2404/macos-27.3-26C5035r/opd2404_macos/tree/build/verified-root-{build}"
    for name in ("OS", "SystemOS", "App"):
        record = json.loads((policies / name / "verification.json").read_text())
        check(f"signature of {name}", record["image_sha256"] == volumes[name.lower() + "_image_sha256"]
              and (policies / name / "manifest.header.bin").read_bytes() in ram["kernel.macho.vroot"])
    root = ROOT / "out/ufs-100g/unixnu-root.img"
    with root.open("rb") as stream:
        header = stream.read(4096)
    windows = {}
    for index in range(struct.unpack_from("<I", header, 12)[0]):
        name, _, _, _, _, digest = struct.unpack_from("<32sQQII32s", header, 24 + 128 * index)
        windows[name.rstrip(b"\0").decode()] = digest.hex()
    check(f"{root.name} holds {build}", all(windows.get(n) == volumes[n.lower() + "_image_sha256"] for n in ("OS", "SystemOS", "App")))

    trusted = ram["kernel.macho.trustcache"]
    lists = sorted((ROOT / f"out/build/ipsw/{build}").glob("*.trustcache"))
    check(f"trust lists of {build}", len(lists) == 3 and all(p.read_bytes()[-1200:-40] in trusted for p in lists))
    metal = ROOT / "out/gpu-a750-inputs/linux-native-metal-r3"
    check("the driver is trusted", bytes.fromhex(re.search(r'"cdhash": "([0-9a-f]{40})"', (metal / "plugin-build.json").read_text())[1]) in trusted)

    absentd = json.loads((ROOT / "out/power-caihong/absentd/report.json").read_text())
    check("the stand-in for blocked services is trusted", bytes.fromhex(absentd["cdhash"]) in trusted)
    video = json.loads((ROOT / "out/power-caihong/video-service/report.json").read_text())
    check("the video plug-in is trusted", bytes.fromhex(video["cdhash"]) in trusted)
    check("the kernel shows the video plug-in to the system", b"/private/var/ngpu/video\0" in ram["kernel.macho"])
    check("the kernel shows the Mac OS X SystemVersion over CoreServices",
          b"/private/var/ngpu/coreos\0" in ram["kernel.macho"]
          and b"/System/Library/CoreServices\0" in ram["kernel.macho"]
          and b"/System/Volumes/Preboot/Cryptexes/OS/System/Library/CoreServices\0" in ram["kernel.macho"]
          and b"ProductName" in files.get("coreos/SystemVersion.plist", b"")
          and b"Mac OS X" in files.get("coreos/SystemVersion.plist", b"")
          and files.get("coreos/.SystemVersionPlatform.plist") == files.get("coreos/SystemVersion.plist"))
    check("the kernel looks for the stand-in", b"/private/var/ngpu/bin/unixnu-absentd" in ram["kernel.macho"])
    check("only the two blocked services", b"/usr/libexec/mobileactivationd,/usr/libexec/cryptexd\0" in ram["kernel.macho"])
    check("the reason of a restart", b"PADBTPAN" in ram["kernel.macho"] and b"power chip: no log" in ram["kernel.macho"])
    diagnostics = [name for name in (b"opd2404_dpu_region", b"opd2404_touch_inject", b"opd2404_gpu_sync") if name in ram["kernel.macho"]]
    check("no screen diagnostics in the kernel", not diagnostics, diagnostics or "")
    check("movie layers", b"OPD2404 video-layer: accepted" in ram["kernel.macho"])
    check("video firmware", sha(files.get("firmware/qcom/sm8650/caihong/vpu33_4v.mbn", b"")).startswith(VIDEO_FIRMWARE))
    parts = {"NativeAdrenoMetal": list(metal.rglob("Contents/MacOS/NativeAdrenoMetal")),
             "OPD2404Audio": list((ROOT / "out/power-caihong/audio-hal").rglob("Contents/MacOS/OPD2404Audio")),
             "startup.sh": [ROOT / "package/startup/startup.sh"],
             "PadVideoService": [ROOT / "out/power-caihong/video-service/video/PadVideoService.bundle/Contents/MacOS/PadVideoService"],
             "Fastboot": [ROOT / "out/power-caihong/fastboot-app/Library/Application Support/UniXNU/Fastboot/Fastboot.app/Contents/MacOS/Fastboot"],
             "unixnu-absentd": [ROOT / "out/power-caihong/absentd/bin/unixnu-absentd"],
             "org.unixnu.startup.plist": [ROOT / "package/startup/org.unixnu.startup.plist"],
             "hardware-log.sh": [ROOT / "package/hardware-log/hardware-log.sh"],
             "org.unixnu.hardware-log.plist": [ROOT / "package/hardware-log/org.unixnu.hardware-log.plist"],
             "power-guard.sh": [ROOT / "package/power-guard/power-guard.sh"]}
    for name, sources in parts.items():
        inside = [sha(data) for path, data in files.items() if path.endswith("/" + name)]
        check(f"{name} is the current build", inside and set(inside) <= {sha(p.read_bytes()) for p in sources}, f"{len(inside)} in the image")
    app = {path for path in files if "/Fastboot.app/" in path}
    check("Fastboot.app is sealed", any(path.endswith("/_CodeSignature/CodeResources") for path in app), f"{len(app)} files")
    print("ALL OK" if good else "DO NOT USE THIS IMAGE")
    sys.exit(not good)


if __name__ == "__main__":
    main()
