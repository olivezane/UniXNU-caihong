#!/usr/bin/env python3
"""check_button_probe.py PROBE_BIN...: count the panel pictures in which one of the three window buttons lost its colour.
A button that is only an outline has far fewer coloured pixels than the small button at rest."""
import struct, sys
import numpy as np
def shots(path):
    data = open(path, 'rb').read(); pos = 0
    while pos + 24 <= len(data):
        _, kind, state, when, w, h = struct.unpack_from('<4siifII', data, pos); pos += 24
        yield kind, state, when, np.frombuffer(data, np.uint8, 4 * w * h, pos).reshape(h, w, 4)[..., 2::-1].astype(int); pos += 4 * w * h
def areas(p):
    r, g, b = p[..., 0], p[..., 1], p[..., 2]
    return np.array([((r > 170) & (g < 140) & (b < 140)).sum(), ((r > 190) & (g > 140) & (b < 110)).sum(), ((g > 130) & (r < 140) & (b < 120)).sum()])
if __name__ == '__main__':
    for path in sys.argv[1:]:
        all_ = list(shots(path)); rest = areas(all_[0][3]); big = bad = 0; when = []
        for kind, state, t, p in all_:
            if kind: continue
            a = areas(p); bright = areas(p).sum()
            # the buttons at rest: every area is close to the reference (a pressed one changes only its shade)
            left = p[:, :60].reshape(-1, 3)
            moved = np.abs(p - all_[0][3])[80:200, 80:].sum(axis=2) > 60
            if moved.mean() < 0.04: continue
            big += 1
            if (a < 0.6 * rest).any(): bad += 1; when.append(round(t, 2))
        print(f'{path}: enlarged {big}, garbled {bad}', when[:12])
