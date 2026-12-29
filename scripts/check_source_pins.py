#!/usr/bin/env python3
"""Compare the source checkouts with configs/companion-pins.toml. Reads only; local patches on top of a pinned commit are allowed."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tomllib


def problems(root):
    pins = tomllib.loads((root / "configs/companion-pins.toml").read_text())["companion"]
    for name, pin in pins.items():
        checkout = root / pin["path"]
        # Without its own .git, git would answer with the commit of this repository.
        if not (checkout / ".git").exists():
            # "only_with" names the variable of an optional build that needs the checkout.
            if "only_with" in pin and os.environ.get(pin["only_with"]) != "1":
                continue
            yield f"{name}: {pin['path']} is missing; check out {pin['commit']} of https://github.com/{pin['repository']}"
            continue
        head = subprocess.check_output(["git", "-C", checkout, "rev-parse", "HEAD"], text=True).strip()
        if head != pin["commit"]:
            yield f"{name}: {pin['path']} is at {head}, configs/companion-pins.toml says {pin['commit']}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    found = list(problems(parser.parse_args().root))
    if found:
        sys.exit("\n".join(found))
    print("source checkouts match configs/companion-pins.toml")
