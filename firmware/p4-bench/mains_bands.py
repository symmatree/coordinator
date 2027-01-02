#!/usr/bin/env python3
"""The sensor's row time from the bands mains lighting puts in its frames (claim 5 in experiments.md).

    mains_bands.py <directory with NNN_Gr.jpg and NNN_Gb.jpg> 003 005 020 [--mains 60]

Lights on the mains brighten twice a cycle, so each frame has a bright band every half cycle down its
rows. Two frames of one scene differ in where the bands fall: the rows' (a - b) / (a + b) takes the scene
out and leaves a sinusoid, fitted with a cubic for the rest. Needs a still scene, 8 pixels bright.
"""

import argparse
import itertools
import pathlib

import numpy as np
from PIL import Image
from scipy.optimize import least_squares


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("dir", type=pathlib.Path)
    p.add_argument("frames", nargs="+")
    p.add_argument("--mains", type=float, default=60.0)
    a = p.parse_args()
    green = {f: sum(np.asarray(Image.open(a.dir / f"{f}_{c}.jpg")).astype(float) for c in ("Gr", "Gb")) / 2 - 16
             for f in a.frames}
    rows = np.arange(1296) * 2 + 0.5
    found = []
    for (f, g), (name, cols) in itertools.product(
            itertools.combinations(a.frames, 2),
            (("left", slice(0, 768)), ("middle", slice(768, 1536)), ("all", slice(None)))):
        x, y = green[f][:, cols], green[g][:, cols]
        ok = (x + y > 12) & (x < 200) & (y < 200)
        n = ok.sum(1)
        r = np.where(ok, x - y, 0).sum(1) / np.maximum(np.where(ok, x + y, 0).sum(1), 1)
        k = n > 30
        if k.sum() < 800:
            continue

        def miss(q: np.ndarray) -> np.ndarray:
            t = 2 * np.pi * rows[k] / q[2]
            return q[0] * np.cos(t) + q[1] * np.sin(t) + np.polyval(q[3:], rows[k] / 2592 - 0.5) - r[k]

        best = min((least_squares(miss, [0.1, 0.1, s, 0, 0, 0, 0], loss="soft_l1", f_scale=0.03)
                    for s in range(260, 381, 15)), key=lambda q: q.cost)
        period = best.x[2]
        found.append(1e6 / (2 * a.mains) / period)
        print(f"{f} {g} {name:6s} band every {period:.1f} rows: {found[-1]:.2f} us a row; "
              f"amplitude {np.hypot(*best.x[:2]):.2f}, median miss {np.median(abs(best.fun)):.3f}")
    print(f"row time: median {np.median(found):.2f} us, from {min(found):.2f} to {max(found):.2f}, "
          f"for mains at {a.mains} Hz; 2592 rows {np.median(found) * 2.592:.1f} ms")


if __name__ == "__main__":
    main()
