#!/usr/bin/env python3
"""show_button_probe.py PROBE_BIN SHEET.png: pictures of tablet_button_probe.sh side by side. Red frame: the window server's own picture."""
import struct, sys
from PIL import Image, ImageDraw
data = open(sys.argv[1], 'rb').read(); pos = 0; shots = []
while pos + 24 <= len(data):
    tag, kind, state, when, w, h = struct.unpack_from('<4siifII', data, pos); pos += 24
    assert tag == b'PIX'.ljust(4, b'\0')
    shots.append((kind, state, when, Image.frombytes('RGB', (w, h), data[pos:pos + 4 * w * h], 'raw', 'BGRX'))); pos += 4 * w * h
shots = [s for s in shots if s[0] == 2] or shots
names = ['none', 'close', 'mini', 'zoom']; cw, ch, cols = 400, 200, 6
sheet = Image.new('RGB', (cols * (cw + 6), (len(shots) + cols - 1) // cols * (ch + 18) or 1), (90, 90, 90)); d = ImageDraw.Draw(sheet)
for i, (kind, state, when, image) in enumerate(shots):
    x, y = i % cols * (cw + 6), i // cols * (ch + 18)
    sheet.paste(image.crop((0, 0, cw, ch)) if kind != 2 else image.crop((40, 20, 440, 220)), (x, y + 14)); d.text((x, y), f"{['panel','expected','offscreen'][kind]} {names[state]} {when:.2f}", fill='white')
    if kind: d.rectangle((x, y + 14, x + cw, y + 14 + ch), outline='red')
sheet.save(sys.argv[2]); print(len(shots), 'pictures,', sum(1 for s in shots if not s[0]), 'from the panel')
