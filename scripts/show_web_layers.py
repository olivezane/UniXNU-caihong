#!/usr/bin/env python3
"""show_web_layers.py PREFIX [--short]: compare what WebKit draws with what WindowServer shows for scripts/tablet/web_layers.html, cell by cell."""
import json, sys
from PIL import Image, ImageChops
p = sys.argv[1]
cells = json.load(open(p + ".json"))
web, screen = (Image.open(f"{p}-{n}.png").convert("RGB") for n in ("web", "screen"))
k = web.width / 1300
screen = screen.crop((0, screen.height - web.height, web.width, screen.height))
rows = {}
for kind, x, y, w, h in cells:
    box = [round(v * k) for v in (x, y, x + w, y + h)]
    a, b = web.crop(box), screen.crop(box)
    bad = sum(max(q) > 90 for q in ImageChops.difference(a, b).get_flattened_data()) / (a.width * a.height)
    rows.setdefault(kind, []).append(f"{w}x{h}:" + (f"{round(bad * 100)}%" if bad > .03 else "ok"))
if "--short" in sys.argv:
    print("  " + "  ".join(f"{k}:{sum(not c.endswith(':ok') for c in r)}" for k, r in rows.items()), f"(wrong, of {len(next(iter(rows.values())))})")
else:
    for kind, r in rows.items():
        print(f"{kind:12}", " ".join(r))
