#!/usr/bin/env python3
"""Cross-compile and sign the decoder plug-in that gives sandboxed programs the tablet's video hardware (drivers/PadVideoService)."""
import hashlib
import json
import os
import plistlib
import runpy
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / ".cache/pad-metal-linux"
SRC = ROOT / "drivers/PadVideoService/PadVideoService.c"
OUT = ROOT / "out/power-caihong/video-service"
NAME = "PadVideoService"
BUNDLE_ID = "org.unixnu.opd2404.videoservice"
# In the add-on. The kernel shows this directory among the system's own plug-ins (patches/xnu/opd2404-video-plugin-view.patch).
BUNDLE_REL = f"video/{NAME}.bundle"
CODECS = {"avc1": "AVC", "hvc1": "HEVC", "vp09": "VP9", "av01": "AV1"}
# Above Apple's software decoders, below the 400 of the kernel's own entries: a program that may open the decoder keeps doing so itself.
RATING = 300
VIDEO_TOOLBOX = "/System/Library/Frameworks/VideoToolbox.framework/Versions/A/VideoToolbox"


def info_plist():
    return {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleExecutable": NAME,
        "CFBundleIdentifier": BUNDLE_ID,
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": NAME,
        "CFBundlePackageType": "BNDL",
        "CFBundleShortVersionString": "1.0",
        "CFBundleSupportedPlatforms": ["MacOSX"],
        "CFBundleVersion": "1",
        "LSMinimumSystemVersion": "27.0",
        "CMClassImplementations": [{
            "CMClassID": "com.apple.videotoolbox.videodecoder",
            "CMClassImplementationID": f"{BUNDLE_ID}.{name.lower()}",
            "CMClassImplementationName": f"OPD2404 Video Decoder - {name}",
            "CMClassImplementationVersion": 1,
            "CMExecutableArchitectures": ["arm64e"],
            "CMFactoryFunction": "PadVideoServiceCreateInstance",
            "CMMatchingInfo": {"VTCodecType": codec, "VTIsHardwareAccelerated": True, "VTRating": RATING},
        } for codec, name in CODECS.items()],
    }


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    contents = OUT / BUNDLE_REL / "Contents"
    (contents / "MacOS").mkdir(parents=True)
    binary, plist = contents / "MacOS" / NAME, contents / "Info.plist"
    plist.write_bytes(plistlib.dumps(info_plist()))
    llvm = WORK / "llvm-apt/sysroot/usr"
    sdk = WORK / "sdk-extract/Library/Developer/CommandLineTools/SDKs/MacOSX27.2.sdk"
    clang = str(WORK / "bin/clang")
    env = dict(os.environ, PATH=f"{WORK / 'bin'}:{os.environ['PATH']}", PAD_METAL_SDK=str(sdk), PAD_METAL_BIN=str(WORK / "bin"),
               PAD_METAL_LLVM=str(llvm / "lib/llvm-24/bin"), LD_LIBRARY_PATH=f"{llvm}/lib/x86_64-linux-gnu:{llvm}/lib/llvm-24/lib")
    target = ["-target", "arm64e-apple-macos27.0", "-isysroot", str(sdk)]
    with tempfile.TemporaryDirectory() as folder:
        # Two steps: the Linux wrapper links against a view of the SDK that has no headers.
        obj = Path(folder) / f"{NAME}.o"
        subprocess.run([clang, *target, "-c", SRC, "-o", obj, "-O2", "-g0", "-Wall", "-Wextra", "-Werror", "-Wno-four-char-constants",
                        "-fvisibility=hidden"], env=env, check=True)
        # That view has no VideoToolbox either: this stands in for it and only names the two symbols the plug-in takes from there.
        names, stub = Path(folder) / "names.c", Path(folder) / "VideoToolbox.dylib"
        names.write_text("const void *kVTVideoDecoderSpecification_DecoderID; void VTSelectAndCreateVideoDecoderInstance(void) {}\n")
        subprocess.run([clang, *target, "-dynamiclib", "-install_name", VIDEO_TOOLBOX, "-compatibility_version", "1", "-o", stub, names],
                       env=env, check=True)
        subprocess.run([clang, *target, "-bundle", "-framework", "CoreFoundation", "-o", binary, obj, stub], env=env, check=True)
    subprocess.run([llvm / "lib/llvm-24/bin/llvm-strip", "-x", binary], env=env, check=True)
    subprocess.run([ROOT / ".cache/runtime-tools/ldid16k", "-S", "-Hsha256", f"-I{BUNDLE_ID}", binary], env=env, check=True)
    verify = runpy.run_path(str(ROOT / "scripts/build_pad_audio_hal.py"))["verify_and_cdhash"]
    report = dict(verify(binary, BUNDLE_ID), source=str(SRC.relative_to(ROOT)), bundle=BUNDLE_REL,
                  files={str(path.relative_to(OUT)): hashlib.sha256(path.read_bytes()).hexdigest() for path in (binary, plist)})
    (OUT / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{BUNDLE_REL}: cdhash {report['cdhash']}, {report['bytes']} bytes")


if __name__ == "__main__":
    main()
