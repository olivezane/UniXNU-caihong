#!/usr/bin/env python3
"""Renew the trust lists in out/first-boot/base-addon, next to UniXNU's APFS boot shim, for the macOS build in board.toml.

The kernel starts only programs that are on these lists, so they must come from the same IPSW as the system on the tablet.
"""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tomllib

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / "sources/UniXNU/scripts"
COMPONENTS = ("StaticTrustCache", "Cryptex1,SystemTrustCache", "Cryptex1,AppTrustCache")


def main():
    build = sys.argv[1] if len(sys.argv) > 1 else tomllib.loads((ROOT / "board.toml").read_text())["ipsw"]["build"]
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "out/first-boot/base-addon"
    shim = ROOT / "out/first-boot/shim"
    lists = {}
    for record in (ROOT / "out/build/ipsw" / build).glob("*.trustcache.json"):
        data, path = json.loads(record.read_text()), record.with_suffix("")
        if hashlib.sha256(path.read_bytes()).hexdigest() != data["sha256"]:
            raise SystemExit(f"{path} differs from its record")
        lists[data["component"]] = path
    if set(lists) != set(COMPONENTS):
        raise SystemExit(f"The trust lists of {build} are missing: unixnu ipsw fetch -D . --os macos-27")
    out.mkdir(parents=True, exist_ok=True)
    profile, trust, addon = out / "profile-trust.bundle", out / "owner-trust.bundle", out / "gpu-addon.bin"
    subprocess.run([sys.executable, CORE / "bundle-ipsw-trust.py", profile, *(lists[name] for name in COMPONENTS)], check=True)
    subprocess.run([sys.executable, CORE / "trust-append-module.py", profile, trust, (shim / "cdhash.txt").read_text().strip()], check=True)
    record = {key: dict(path=str(path.relative_to(ROOT)), sha256=hashlib.sha256(path.read_bytes()).hexdigest())
              for key, path in (("addon", addon), ("owner_trust", trust))}
    record["note"] = f"UniXNU's APFS boot shim and Apple's trust lists of {build}. The Metal bundle is added by stage_pad_dualmode.py."
    (out / "runtime.json").write_text(json.dumps(record, indent=1) + "\n")
    print(f"trust lists of {build}: {record['owner_trust']['sha256'][:16]}")


if __name__ == "__main__":
    main()
