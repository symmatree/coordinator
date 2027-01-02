#!/usr/bin/env python3
"""Where the PPS LED's light goes out, by row and lock offset (claim 5 in experiments.md).

    led_sweep.py <directory split_stream.py wrote> [--exposure-lines 190]

The recording it reads: a dark room with the coordinator's PPS light in view, 20 ms of exposure, and the alignment offset stepped
from -32 to +32 ms in 4 ms steps, in a shuffled order, 30 frames each.

Frames are averaged by offset, and in blocks of 8 x 8 red pixels. A block's light, between its level at the
earliest offsets (lit) and the latest (dark), is the part of the row's exposure that came before the light
went out. That is fitted over blocks and offsets for the row time and for when the middle row is read.
Blocks that saturate are left out. The errors are from resampling patches of the picture.
"""

import argparse
import collections
import csv
import pathlib

import numpy as np
from PIL import Image
from scipy.optimize import least_squares

LINE_MS = 15648 / 595.2e6 * 1e3


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("dir", type=pathlib.Path)
    p.add_argument("--stem", default="run")
    p.add_argument("--exposure-lines", type=int, default=190)
    p.add_argument("--least", type=float, default=0.3, help="light a block needs, of 255")
    a = p.parse_args()
    exposure = a.exposure_lines * LINE_MS
    groups = collections.defaultdict(list)
    for r in csv.DictReader((a.dir / f"{a.stem}_frames.csv").open()):
        if r["status"] == "good" and r["pulse"]:
            ms = float(r["err_us"]) / 1000
            if abs(ms - round(ms * 2) / 2) < 0.1:
                groups[round(ms * 2) / 2].append(r["frame"].zfill(3))
    offsets = sorted(k for k, v in groups.items() if len(v) >= 10)
    mean = [np.mean([np.asarray(Image.open(a.dir / f"{a.stem}_{f}_R.jpg")).astype(np.float32)
                     for f in groups[k]], 0) for k in offsets]
    block = np.stack([m.reshape(162, 8, 288, 8).mean((1, 3)) for m in mean])
    peak = mean[0].reshape(162, 8, 288, 8).max((1, 3))
    lit, dark = block[:3].mean(0), block[-3:].mean(0)
    ys, xs = np.nonzero((lit - dark > a.least) & (peak < 200))
    rows, light = ys * 16 + 8.0, (lit - dark)[ys, xs]
    part = (block[:, ys, xs] - dark[ys, xs]) / light
    weight = np.sqrt(np.minimum(light, 5))
    off = np.array(offsets)

    def fit(i: np.ndarray, line_us: float | None = None) -> np.ndarray:
        def miss(q: np.ndarray) -> np.ndarray:
            line = q[1] if line_us is None else line_us
            read = off[:, None] + q[0] + (rows[i] - 1296) * line / 1000
            return ((np.clip((exposure - read) / exposure, 0, 1) - part[:, i]) * weight[i]).ravel()
        return least_squares(miss, [2.5, 26.0][: 2 if line_us is None else 1], loss="soft_l1", f_scale=0.1).x

    everything = np.arange(len(rows))
    patch = np.unique(np.stack([ys // 3, xs // 4], 1), axis=0, return_inverse=True)[1].ravel()
    rng = np.random.default_rng(0)
    draws = [np.concatenate([everything[patch == g] for g in rng.choice(patch.max() + 1, patch.max() + 1)])
             for _ in range(100)]
    both, spread = fit(everything), np.std([fit(i) for i in draws], 0)
    fixed, fixed_spread = fit(everything, LINE_MS * 1000), np.std([fit(i, LINE_MS * 1000) for i in draws], 0)
    print(f"offsets {offsets}\n{len(rows)} blocks in {patch.max() + 1} patches, rows {rows.min():.0f}-{rows.max():.0f}")
    print(f"row time {both[1]:.1f} +- {spread[1]:.1f} us")
    print(f"middle row read {both[0]:.2f} +- {spread[0]:.2f} ms after the light goes out at offset 0; with the row "
          f"time held at {LINE_MS * 1000:.2f} us, {fixed[0]:.2f} +- {fixed_spread[0]:.2f}; "
          f"expected {a.exposure_lines / 2 * LINE_MS:.2f}")


if __name__ == "__main__":
    main()
