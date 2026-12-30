#!/usr/bin/env python3
"""Cross-compile and sign TouchKeyboard.app, the on-screen keyboard (package/touch-keyboard)."""
import hashlib
import json
import os
import plistlib
import re
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / ".cache/pad-metal-linux"
SRC = ROOT / "package/touch-keyboard"
OUT = ROOT / "out/power-caihong/touch-keyboard"
NAME = "TouchKeyboard"
# install_touch_keyboard.sh puts it into the owner's folder. It must not be in the boot image: macOS takes a program of its trust list for one of its own
# and refuses it the permission to type.
BUNDLE_REL = "ScreenKeyboard.app"
# macOS takes a program for an input method only with ".inputmethod." in its name.
BUNDLE_ID = "org.unixnu.inputmethod.ScreenKeyboard"
INFO = {
    "CFBundleDevelopmentRegion": "en",
    "CFBundleExecutable": NAME,
    "CFBundleIdentifier": BUNDLE_ID,
    "CFBundleInfoDictionaryVersion": "6.0",
    "CFBundleName": "ScreenKeyboard",
    "CFBundlePackageType": "APPL",
    "CFBundleShortVersionString": "1.0",
    "CFBundleSupportedPlatforms": ["MacOSX"],
    "CFBundleVersion": "1",
    "LSMinimumSystemVersion": "27.0",
    "LSUIElement": True,
    "NSPrincipalClass": "NSApplication",
    # As in Assistive Control.app and CharacterPalette.app of 26C91.
    "InputMethodType": "palette",
    "InputMethodConnectionName": f"{BUNDLE_ID}_Connection",
    "InputMethodServerControllerClass": "TouchKeyboardController",
    "TISInputSourceID": BUNDLE_ID,
}


# The linker's view of the SDK lacks these; stand-ins take their place there. The names come from the SDK's own lists, so a wrong one fails here.
STAND_INS = {
    "AppKit": "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit",
    "InputMethodKit": "/System/Library/Frameworks/InputMethodKit.framework/Versions/A/InputMethodKit",
    "HIToolbox": "/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox",
}


def exported(sdk, path):
    """Names in the .tbd of one library, as the object file spells them."""
    text = (sdk / (path.lstrip("/") + ".tbd")).read_text()
    names = set()
    for key, items in re.findall(r"(symbols|objc-classes|objc-ivars|weak-symbols):\s*\[(.*?)\]", text, re.S):
        for name in re.findall(r"'([^']+)'|([^\s,']+)", items):
            name = name[0] or name[1]
            names |= {f"_OBJC_CLASS_$_{name}", f"_OBJC_METACLASS_$_{name}"} if key == "objc-classes" else {name}
    return names


def stand_ins(run, nm, sdk, obj, folder):
    wanted = {line.split()[-1] for line in subprocess.run([nm, "-u", obj], check=True, capture_output=True, text=True).stdout.splitlines() if line.strip()}
    made = []
    for name, path in STAND_INS.items():
        names = sorted(wanted & exported(sdk, path))
        source, library = folder / f"{name}.c", folder / f"{name}.dylib"
        source.write_text("".join(f'int s{i} __asm__("{symbol}") = 1;\n' for i, symbol in enumerate(names)))
        run(["-dynamiclib", "-install_name", path, "-compatibility_version", "1", "-o", library, source])
        made.append(library)
    return made


def sign(app, binary, env):
    # ldid writes the rule "signed with a certificate of Apple" into every signature. This one has none, so macOS would keep the owner's permission
    # and refuse it all the same (tccd: matchesCodeRequirement -67050). Without a rule the program is known by its hash: a new build has to be allowed
    # again. A certificate of our own does not help, AMFI kills the program ("local signing public key not in ...").
    nothing = struct.pack(">3I", 0xfade0c01, 12, 0)
    with tempfile.NamedTemporaryFile() as rules:
        rules.write(nothing)
        rules.flush()
        subprocess.run([ROOT / ".cache/runtime-tools/ldid16k", "-S", f"-Q{rules.name}", "-Hsha256", app], env=env, check=True)
    if nothing not in binary.read_bytes():
        raise SystemExit(f"{NAME}: the signature asks for a certificate")


def main():
    # --trial: shows the keys, writes pictures of them to /tmp and does not ask to be allowed to type.
    trial = "--trial" in sys.argv[1:]
    ident = BUNDLE_ID + (".trial" if trial else "")       # beside the installed one, not in its place
    info = {key: value.replace(BUNDLE_ID, ident) if isinstance(value, str) else value for key, value in INFO.items()}
    shutil.rmtree(OUT, ignore_errors=True)
    app = OUT / BUNDLE_REL
    contents = app / "Contents"
    (contents / "MacOS").mkdir(parents=True)
    binary, plist = contents / "MacOS" / NAME, contents / "Info.plist"
    plist.write_bytes(plistlib.dumps(info))
    llvm = WORK / "llvm-apt/sysroot/usr"
    sdk = WORK / "sdk-extract/Library/Developer/CommandLineTools/SDKs/MacOSX27.2.sdk"
    clang = str(WORK / "bin/clang")
    env = dict(os.environ, PATH=f"{WORK / 'bin'}:{os.environ['PATH']}", PAD_METAL_SDK=str(sdk), PAD_METAL_BIN=str(WORK / "bin"),
               PAD_METAL_LLVM=str(llvm / "lib/llvm-24/bin"), LD_LIBRARY_PATH=f"{llvm}/lib/x86_64-linux-gnu:{llvm}/lib/llvm-24/lib")
    target = ["-target", "arm64e-apple-macos27.0", "-isysroot", str(sdk), "-fobjc-arc"]
    with tempfile.TemporaryDirectory() as folder:
        obj = Path(folder) / "main.o"
        subprocess.run([clang, *target, "-c", SRC / f"{NAME}.m", "-o", obj, "-O2", "-g0", "-Wall", "-Wextra", "-Werror", *(["-DTK_TRIAL"] if trial else [])], env=env, check=True)
        libraries = stand_ins(lambda args: subprocess.run([clang, *target[:4], *args], env=env, check=True), llvm / "lib/llvm-24/bin/llvm-nm", sdk, obj, Path(folder))
        frameworks = [x for name in ("Foundation", "CoreFoundation", "CoreGraphics", "IOKit") for x in ("-framework", name)]
        # Before the login SkyLight lets a program post keys only when it has this section (app_permitted_to_connect_or_launch, 26C91: getsectbyname
        # and nothing else). Empty, as in Apple's Assistive Control.
        prelogin = ("__CGPreLoginApp", "__cgpreloginapp")
        subprocess.run([clang, *target, *frameworks, "-Wl,-sectcreate," + ",".join(prelogin) + ",/dev/null", "-o", binary, obj, *libraries], env=env, check=True)
    subprocess.run([llvm / "lib/llvm-24/bin/llvm-strip", "-x", binary], env=env, check=True)
    # Checked in the stripped file, in the 16 byte name fields of the section header.
    if b"".join(name.encode().ljust(16, b"\0") for name in reversed(prelogin)) not in binary.read_bytes():
        raise SystemExit(f"{NAME}: the login window would not take its keys")
    sign(app, binary, env)
    verify = runpy.run_path(str(ROOT / "scripts/build_pad_audio_hal.py"))["verify_and_cdhash"]
    report = dict(verify(binary, ident, 2), bundle=BUNDLE_REL, trial=trial,
                  files={str(path.relative_to(OUT)): hashlib.sha256(path.read_bytes()).hexdigest() for path in (binary, plist, contents / "_CodeSignature/CodeResources")})
    (OUT / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{NAME}.app{' (trial)' if trial else ''}: cdhash {report['cdhash']}, {report['bytes']} bytes")


if __name__ == "__main__":
    main()
