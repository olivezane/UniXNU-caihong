#!/usr/bin/env python3
"""Stage WCN7850 firmware with the board's signed Metal runtime."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import runpy
import shutil
import subprocess
import sys
import tomllib

ROOT = Path(__file__).resolve().parents[1]
PREFIX = "firmware/ath12k/WCN7850/hw2.0"
PUBLIC = {
    "amss.bin": "43aadfd3df887f27de74020273aee484bac6a31dd53068f91baf2a9b094d6a68",
    "m3.bin": "0e72f44df7defc269fe92dcea25d4d409046c04b77d41c510c52879b3dfc1055",
    "Notice.txt": "515bf4c9d620a87458e4447fe01a0e9bc384d1c3e0037cc4c3d2037b1ff25525",
}
STOCK = {
    "board.bin": ("bdwlan.elf", "234d4007e2f8d77fc102c4ddbfb779bd1e980704848e6af033a174bff3f0f9bc"),
    "regdb.bin": ("regdb.bin", "b16bf3cd845604f74054c929ad75bd6e204f08396991097716f1145498315362"),
}

def station_service(out, owner_trust, extra_hashes=()):
    sys.path.insert(0, str(ROOT / "scripts"))
    from pad_wifi_module import stage
    module = stage(ROOT / "out/wifi-wcn7850/supplicant")
    work = ROOT / ".cache/pad-metal-linux"
    llvm = work / "llvm-apt/sysroot/usr"
    env = dict(os.environ, PATH=f"{work}/bin:{os.environ['PATH']}", PAD_METAL_BIN=str(work / "bin"),
               PAD_METAL_LLVM=str(llvm / "lib/llvm-24/bin"),
               PAD_METAL_SDK=str(work / "sdk-extract/Library/Developer/CommandLineTools/SDKs/MacOSX27.2.sdk"),
               LD_LIBRARY_PATH=f"{llvm}/lib/x86_64-linux-gnu:{llvm}/lib/llvm-24/lib")
    # The build asks xcrun only for the macOS SDK.
    xcrun = out / "bin/xcrun"
    xcrun.parent.mkdir(exist_ok=True)
    xcrun.write_text(f'#!/bin/sh\ncase "$*" in *macosx*--show-sdk-path*) echo "{env["PAD_METAL_SDK"]}";; *) exit 1;; esac\n')
    xcrun.chmod(0o755)
    env["PATH"] = f"{xcrun.parent}:{env['PATH']}"
    subprocess.run([sys.executable, module / "tools/build-supplicant.py", "--target", "macos"], env=env, check=True)
    binary = out / "unixnu-wpa_supplicant"
    shutil.copy2(module / "out/wpa-macos/bin/wpa_supplicant", binary)
    identifier = "org.unixnu.wifi.supplicant"
    entitlements = out / "supplicant-entitlements.plist"
    entitlements.write_bytes(plistlib.dumps({}))
    subprocess.run([ROOT / ".cache/runtime-tools/ldid16k", f"-S{entitlements}", "-Hsha256",
                    f"-I{identifier}", binary], check=True)
    sys.path.insert(0, str(ROOT / "toolchain"))
    from macho_signature import inspect
    signature = inspect(binary, identifier, subtypes=(0x80000002, 0x81000002))
    prior = ROOT / owner_trust["path"]
    if hashlib.sha256(prior.read_bytes()).hexdigest() != owner_trust["sha256"]:
        raise ValueError("The signed GPU runtime trust bundle differs from the recorded input")
    trust = out / "owner-trust.bundle"
    subprocess.run([sys.executable, ROOT / "sources/UniXNU/scripts/trust-append-module.py", prior, trust,
                    signature["cdhash"], *extra_hashes], check=True)
    # The macOS addon installs Library entries on Data before launchd starts.
    job = dict(Label=identifier, ProgramArguments=["/private/var/ngpu/bin/unixnu-wpa_supplicant", "-Dsheng",
               "-ien0", "-c/private/var/ngpu/etc/wifi/wpa_supplicant.conf", "-q", "-s"],
               RunAtLoad=True, KeepAlive=True, ThrottleInterval=3, UserName="root", Umask=0o77,
               ProcessType="Interactive")
    entries = [("bin/unixnu-wpa_supplicant", 0o755, binary.read_bytes()),
               ("etc/wifi/wpa_supplicant.conf", 0o644, b"ap_scan=1\n"),
               (f"Library/LaunchDaemons/{identifier}.plist", 0o644, plistlib.dumps(job)),
               # Once: makes en0 a Wi-Fi service. Starts without the Wi-Fi driver stored it as an Ethernet adapter.
               ("Library/Application Support/UniXNU/WifiSetup/wifi-setup.sh", 0o644,
                (ROOT / "package/wifi-setup/wifi-setup.sh").read_bytes()),
               ("Library/LaunchDaemons/org.unixnu.wifi-setup.plist", 0o644,
                (ROOT / "package/wifi-setup/org.unixnu.wifi-setup.plist").read_bytes()),
               # Shuts down before the battery is empty and turns an unused screen off.
               ("Library/Application Support/UniXNU/PowerGuard/power-guard.sh", 0o644,
                (ROOT / "package/power-guard/power-guard.sh").read_bytes()),
               ("Library/LaunchDaemons/org.unixnu.power-guard.plist", 0o644,
                (ROOT / "package/power-guard/org.unixnu.power-guard.plist").read_bytes()),
               # Notes why the tablet started again.
               ("Library/Application Support/UniXNU/Startup/startup.sh", 0o644, (ROOT / "package/startup/startup.sh").read_bytes()),
               ("Library/LaunchDaemons/org.unixnu.startup.plist", 0o644,
                (ROOT / "package/startup/org.unixnu.startup.plist").read_bytes()),
               # Keeps what the drivers say about themselves.
               ("Library/Application Support/UniXNU/HardwareLog/hardware-log.sh", 0o644,
                (ROOT / "package/hardware-log/hardware-log.sh").read_bytes()),
               ("Library/LaunchDaemons/org.unixnu.hardware-log.plist", 0o644,
                (ROOT / "package/hardware-log/org.unixnu.hardware-log.plist").read_bytes())]
    return entries, signature, {"path": str(trust.relative_to(ROOT)), "sha256": hashlib.sha256(trust.read_bytes()).hexdigest()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock", type=Path, help="Directory with the bound tablet's ODM files")
    parser.add_argument("--firmware", type=Path, help="Directory with all five files under their addon names; replaces --stock and --linux-firmware")
    parser.add_argument("--linux-firmware", type=Path, default=Path("/lib/firmware/ath12k/WCN7850/hw2.0"))
    parser.add_argument("--metal", type=Path, default=ROOT / "out/gpu-a750-inputs/linux-metal-guarded/build.json")
    parser.add_argument("--stock-amss", action="store_true", help="Use the bound tablet's selected kiwi/amss20.bin")
    parser.add_argument("--video-firmware", type=Path, help="The tablet's vpu33_4v.mbn; needed for hardware video decoding")
    parser.add_argument("--ssh-key", type=Path, help="Public key of the computer that may log in over SSH from the local network")
    parser.add_argument("--audio-hal", type=Path, help="Output of build_pad_audio_hal.py; adds the CoreAudio plug-in")
    parser.add_argument("--video-service", type=Path, help="Output of build_pad_video_service.py; hardware decoding for sandboxed programs")
    parser.add_argument("--fastboot-app", type=Path, help="Output of build_pad_fastboot_app.py; restarts the tablet into fastboot")
    parser.add_argument("--output", type=Path, default=ROOT / "out/wifi-wcn7850/runtime")
    args = parser.parse_args()
    if not (args.stock or args.firmware):
        parser.error("Give --firmware or --stock")
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    runtime = json.loads(args.metal.read_text())
    base = ROOT / runtime["addon"]["path"]
    if hashlib.sha256(base.read_bytes()).hexdigest() != runtime["addon"]["sha256"]:
        raise ValueError("The source addon differs from its build record")
    codec = runpy.run_path(str(ROOT / "sources/UniXNU/scripts/addon-add-dir.py"))
    existing = codec["read"](base)
    names = {name for name, _, _ in existing}
    entries = existing.copy()
    assets = {}
    stock = dict(STOCK)
    if args.stock_amss:
        stock["amss.bin"] = ("amss20.bin", "4d8b34c21ceef08924989b07227a73e345befcae871f876e492a5676481ecdbf")
    for name, checksum in {**PUBLIC, **{k: v[1] for k, v in stock.items()}}.items():
        body = ((args.firmware / name).read_bytes() if args.firmware else
                (args.stock / stock[name][0]).read_bytes() if name in stock else
                subprocess.check_output(["zstd", "-dc", args.linux_firmware / (name + ".zst")]))
        target = PREFIX + "/" + name
        if hashlib.sha256(body).hexdigest() != checksum or target in names:
            raise ValueError(f"Unexpected WCN7850 firmware input or duplicate addon path: {name}")
        entries.append((target, 0o644, body))
        assets[name] = {"sha256": checksum, "bytes": len(body)}
    if args.video_firmware:
        # PadIrisFirmware.c opens it on the first movie; without it every hardware decode fails.
        bound = json.loads((ROOT / "evidence/opd2404-system-performance.json").read_text())["video_decode_cpu"]["bound_stock_firmware"]
        body = args.video_firmware.read_bytes()
        target = "firmware/qcom/sm8650/caihong/" + Path(bound["android_path"]).name
        if hashlib.sha256(body).hexdigest() != bound["sha256"] or target in names:
            raise ValueError("Unexpected video firmware or duplicate addon path")
        entries.append((target, 0o644, body))
        assets["video"] = {"sha256": bound["sha256"], "bytes": len(body)}
    plugins, plugin_hashes = [], []
    for folder in filter(None, (args.audio_hal, args.video_service, args.fastboot_app)):
        report = json.loads((folder / "report.json").read_text())
        for name, checksum in report["files"].items():
            body = (folder / name).read_bytes()
            if hashlib.sha256(body).hexdigest() != checksum:
                raise ValueError(f"The plug-in differs from its build record: {name}")
            plugins.append((name, 0o755 if "/MacOS/" in name else 0o644, body))
        plugin_hashes.append(report["cdhash"])
    service, signature, trust = station_service(out, runtime["owner_trust"], plugin_hashes)
    service += plugins
    # AuthKit builds the OS name in X-MMe-Client-Info from SystemVersion.plist's
    # ProductName. Apple GSA answers HTTP 503 to "macOS;..." on 27.3.1 and
    # accepts "Mac OS X;..."; the kernel shows this copy over CoreServices.
    ipsw = tomllib.loads((ROOT / "board.toml").read_text())["ipsw"]
    version, build = ipsw["version"], ipsw["build"]
    coreos = plistlib.dumps({
        "BuildID": "F19F2E34-FB3B-11F1-B23D-F814AA4CD761",
        "iOSSupportVersion": ".".join(version.split(".")[:2]),
        "ProductBuildVersion": build,
        "ProductCopyright": "1983-2026 Apple Inc.",
        "ProductName": "Mac OS X",
        "ProductUserVisibleVersion": version,
        "ProductVersion": version,
    })
    service.append(("coreos/SystemVersion.plist", 0o644, coreos))
    service.append(("coreos/.SystemVersionPlatform.plist", 0o644, coreos))
    if args.ssh_key:
        kind, key = args.ssh_key.read_text().split()[:2]
        allowed = f'from="10.0.0.0/8,172.16.0.0/12,192.168.0.0/16" {kind} {key}\n'.encode()
        login, target = ROOT / "package/remote-login", "Library/Application Support/UniXNU/RemoteLogin/"
        service += [(target + "remote-login.sh", 0o644, (login / "remote-login.sh").read_bytes()),
                    (target + "sshd.conf", 0o644, (login / "sshd.conf").read_bytes()),
                    (target + "authorized_keys", 0o644, allowed),
                    ("Library/LaunchDaemons/org.unixnu.remote-login.plist", 0o644,
                     (login / "org.unixnu.remote-login.plist").read_bytes())]
    # Replace any previous disposable association on persistent Data.
    entries.append((PREFIX + "/join.txt", 0o600, b"\n\n"))
    if any(name in names for name, _, _ in service):
        raise ValueError("Duplicate station service entry in the source addon")
    entries.extend(service)
    addon = out / "addon.bin"
    codec["write"](addon, entries)
    if codec["read"](addon) != entries:
        raise ValueError("Wireless addon readback differs")
    runtime.update(firmware=assets, supplicant=signature, owner_trust=trust, addon={"path": str(addon.relative_to(ROOT)),
                                         "sha256": hashlib.sha256(addon.read_bytes()).hexdigest()})
    (out / "build.json").write_text(json.dumps(runtime, indent=2) + "\n")


if __name__ == "__main__":
    main()
