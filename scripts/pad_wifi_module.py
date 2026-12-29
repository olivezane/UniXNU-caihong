#!/usr/bin/env python3
"""Copy sheng's pinned Ath12kWifi module and apply this tablet's patches to the copy; the pinned checkout stays as it is.

As a program: build the copy with its tests on this computer and run them (the supplicant against an offline access point, and
original cfg80211/mac80211 with a simulated radio). Neither needs Wi-Fi hardware.

With UNIXNU_PAD_AWDL=1 both use the newer module with software AWDL (AirDrop), pinned as unixnu-sheng-awdl, and its own patches."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
AWDL = os.environ.get("UNIXNU_PAD_AWDL") == "1"
SHENG = ROOT / ("sources/UniXNU-sheng-awdl" if AWDL else "sources/UniXNU-sheng")
MODULE = SHENG / "drivers/Ath12kWifi"
PATCHES = ROOT / ("patches/wifi/module-awdl" if AWDL else "patches/wifi/module")
# Both modules name the same public sources (source-lock.json is identical).
DEPS = ROOT / "sources/UniXNU-sheng/drivers/Ath12kWifi/deps"
OUTPUT = ROOT / ("out/wifi-wcn7850-awdl" if AWDL else "out/wifi-wcn7850")


def stage(destination: Path, tests: bool = False) -> Path:
    with tempfile.TemporaryDirectory() as scratch:
        fresh = Path(scratch) / "module"
        shutil.copytree(MODULE, fresh, ignore=lambda folder, names: {"out", "deps"} & set(names) if Path(folder) == MODULE else set())
        for patch in sorted(PATCHES.glob("*.patch")):
            if patch.name.startswith("9") and not tests:
                continue
            subprocess.run(["patch", "--silent", "--batch", "--fuzz=0", "-p1", "-d", fresh, "-i", patch], check=True)
        wanted = {p.relative_to(fresh) for p in fresh.rglob("*") if p.is_file()}
        destination.mkdir(parents=True, exist_ok=True)
        for old in destination.rglob("*"):
            name = old.relative_to(destination)
            if name.parts[0] not in ("out", "deps") and old.is_file() and name not in wanted:
                old.unlink()
        # Unchanged files keep their times, so that only what changed is compiled again.
        for name in wanted:
            target = destination / name
            if not target.exists() or target.read_bytes() != (fresh / name).read_bytes():
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(fresh / name, target)
    (destination / "out").mkdir(exist_ok=True)
    deps = destination / "deps"
    if not deps.is_symlink():
        deps.symlink_to(DEPS.resolve())
    return destination


if __name__ == "__main__":
    copy = stage(OUTPUT / "module-test", tests=True)
    tests = ["test-supplicant.py", "test-mainline-runtime.py", "test-control-endpoint.py"]
    # They share no output and run side by side.
    runs = [subprocess.Popen([sys.executable, copy / "tools" / test]) for test in tests]
    failed = max([abs(run.wait()) for run in runs])
    # These lay out the module's source tree again, so one after the other.
    for test in ("test-p2p-awdl.py", "test-awdl-proto.py", "test-reg-range.py") if AWDL else ():
        failed = max(failed, subprocess.run([sys.executable, copy / "tools" / test]).returncode)
    raise SystemExit(failed)
