#!/usr/bin/env python3
"""Cross-compile and sign Fastboot.app, which restarts the tablet into fastboot (package/fastboot-app)."""
import hashlib
import json
import os
import plistlib
import runpy
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / ".cache/pad-metal-linux"
SRC = ROOT / "package/fastboot-app"
OUT = ROOT / "out/power-caihong/fastboot-app"
NAME = "Fastboot"
BUNDLE_ID = "org.unixnu.opd2404.fastboot"
# startup.sh puts it into /Applications.
BUNDLE_REL = f"Library/Application Support/UniXNU/Fastboot/{NAME}.app"
CORE_SERVICES = "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices"
INFO = {
    "CFBundleDevelopmentRegion": "en",
    "CFBundleExecutable": NAME,
    "CFBundleIconFile": NAME,
    "CFBundleIdentifier": BUNDLE_ID,
    "CFBundleInfoDictionaryVersion": "6.0",
    "CFBundleName": NAME,
    "CFBundlePackageType": "APPL",
    "CFBundleShortVersionString": "1.0",
    "CFBundleSupportedPlatforms": ["MacOSX"],
    "CFBundleVersion": "1",
    "LSApplicationCategoryType": "public.app-category.utilities",
    "LSMinimumSystemVersion": "27.0",
    "LSUIElement": True,
    "NSAppleEventsUsageDescription": "用来请系统重启，进入 fastboot。Asks macOS to restart into fastboot.",
}


def icon():
    """An .icns file is a header and one PNG for each size."""
    body = b""
    for kind, size in ((b"ic07", 128), (b"ic08", 256), (b"ic09", 512), (b"ic10", 1024)):
        png = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), SRC / "icon.svg"], check=True, capture_output=True).stdout
        body += kind + struct.pack(">I", len(png) + 8) + png
    return b"icns" + struct.pack(">I", len(body) + 8) + body


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    contents = OUT / BUNDLE_REL / "Contents"
    (contents / "MacOS").mkdir(parents=True)
    (contents / "Resources").mkdir()
    binary, plist, icns = contents / "MacOS" / NAME, contents / "Info.plist", contents / "Resources" / f"{NAME}.icns"
    plist.write_bytes(plistlib.dumps(INFO))
    icns.write_bytes(icon())
    llvm = WORK / "llvm-apt/sysroot/usr"
    sdk = WORK / "sdk-extract/Library/Developer/CommandLineTools/SDKs/MacOSX27.2.sdk"
    clang = str(WORK / "bin/clang")
    env = dict(os.environ, PATH=f"{WORK / 'bin'}:{os.environ['PATH']}", PAD_METAL_SDK=str(sdk), PAD_METAL_BIN=str(WORK / "bin"),
               PAD_METAL_LLVM=str(llvm / "lib/llvm-24/bin"), LD_LIBRARY_PATH=f"{llvm}/lib/x86_64-linux-gnu:{llvm}/lib/llvm-24/lib")
    target = ["-target", "arm64e-apple-macos27.0", "-isysroot", str(sdk)]
    with tempfile.TemporaryDirectory() as folder:
        # The linker's view of the SDK has neither headers nor CoreServices; the second is stood in for by the names used here.
        obj, names, stub = (Path(folder) / name for name in ("main.o", "names.c", "CoreServices.dylib"))
        subprocess.run([clang, *target, "-c", SRC / "Fastboot.c", "-o", obj, "-O2", "-g0", "-Wall", "-Wextra", "-Werror"], env=env, check=True)
        names.write_text("".join(f"void {name}(void) {{}}\n" for name in (
            "AECreateDesc", "AECreateAppleEvent", "AESendMessage", "AEDeterminePermissionToAutomateTarget")))
        subprocess.run([clang, *target, "-dynamiclib", "-install_name", CORE_SERVICES, "-compatibility_version", "1", "-o", stub, names],
                       env=env, check=True)
        subprocess.run([clang, *target, "-framework", "CoreFoundation", "-o", binary, obj, stub], env=env, check=True)
    subprocess.run([llvm / "lib/llvm-24/bin/llvm-strip", "-x", binary], env=env, check=True)
    # The whole bundle, not only the program: Gatekeeper calls an app without sealed resources damaged and does not start it.
    subprocess.run([ROOT / ".cache/runtime-tools/ldid16k", "-S", "-Hsha256", OUT / BUNDLE_REL], env=env, check=True)
    seal = contents / "_CodeSignature/CodeResources"
    verify = runpy.run_path(str(ROOT / "scripts/build_pad_audio_hal.py"))["verify_and_cdhash"]
    report = dict(verify(binary, BUNDLE_ID, 2), bundle=BUNDLE_REL,
                  files={str(path.relative_to(OUT)): hashlib.sha256(path.read_bytes()).hexdigest() for path in (binary, plist, icns, seal)})
    (OUT / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{NAME}.app: cdhash {report['cdhash']}, {report['bytes']} bytes")


if __name__ == "__main__":
    main()
