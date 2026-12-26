#!/usr/bin/env python3
"""Is a frame smaller as one green plane and three differences than as four planes?

    planar_diff.py out.csv stills <still.jpg> [...]      campod stills, made linear, noise optional
    planar_diff.py out.csv planes <run>/frames 005 020   planes the P4 encoded (NNN_R.jpg and so on)

Planes: Gr, Gb - Gr, R - a Gr, B - b Gb, with a and b fitted per frame, offset by 128 and clipped.
Both ways are encoded over a range of qualities, rebuilt, and compared at the same error: the size
that gives the plain planes' PSNR at --quality. PSNR is over the four rebuilt planes together.

--closed takes the differences from the green planes as they will be decoded, so their error does not
carry into the others; the encoder would have to decode each green plane first.

The P4's own planes are no test of this: they have been through the codec at 90 already.

--electrons adds shot noise to the stills, for a pixel holding that many electrons at full scale. A
still has been demosaiced and smoothed, which makes its channels more alike than the sensor's.
"""

import argparse
import csv
import io
import pathlib

import numpy as np
from PIL import Image

BLACK = 16.0
V = np.arange(256) / 255.0
LINEAR = np.where(V <= 0.04045, V / 12.92, ((V + 0.055) / 1.055) ** 2.4)
QUALITIES = (50, 60, 70, 75, 80, 85, 90, 93, 95)


def codec(p: np.ndarray, q: int) -> tuple[int, np.ndarray]:
    b = io.BytesIO()
    Image.fromarray(np.clip(p + 0.5, 0, 255).astype(np.uint8)).save(b, "JPEG", quality=q)
    return b.tell(), np.asarray(Image.open(b)).astype(float)


def psnr(a: list, b: list) -> float:
    return 10 * np.log10(255**2 / np.mean([np.mean((x - y) ** 2) for x, y in zip(a, b)]))


def slope(x: np.ndarray, g: np.ndarray) -> float:
    x, g = x[::7, ::7] - BLACK, g[::7, ::7] - BLACK
    return float((x * g).sum() / max((g * g).sum(), 1))


def compare(planes: list, quality: int, closed: bool) -> tuple:
    r, gr, gb, b = planes
    a, c = slope(r, gr), slope(b, gb)
    plain, diff = [], []
    sent = [gr, gb - gr + 128, r - a * (gr - BLACK) - BLACK + 128, b - c * (gb - BLACK) - BLACK + 128]
    clipped = float(np.mean([np.mean((s < 0) | (s > 255)) for s in sent[1:]]))
    for q in QUALITIES:
        e = [codec(p, q) for p in planes]
        plain.append((psnr(planes, [d for _, d in e]), sum(n for n, _ in e)))
        n0, g0 = codec(gr, q)
        base = g0 if closed else gr
        n1, d1 = codec(gb - base + 128, q)
        g1 = d1 - 128 + g0
        base1 = g1 if closed else gb
        n2, d2 = codec(r - a * (base - BLACK) - BLACK + 128, q)
        n3, d3 = codec(b - c * (base1 - BLACK) - BLACK + 128, q)
        back = [d2 - 128 + BLACK + a * (g0 - BLACK), g0, g1, d3 - 128 + BLACK + c * (g1 - BLACK)]
        diff.append((psnr(planes, back), n0 + n1 + n2 + n3))
    want, size = plain[QUALITIES.index(quality)]
    x, y = np.array(diff).T
    same = float(np.exp(np.interp(want, x, np.log(y)))) if x.min() <= want <= x.max() else float("nan")
    return size, want, same, same / size, a, c, clipped


def from_still(path: pathlib.Path, electrons: float, rng: np.random.Generator) -> list:
    rgb = LINEAR[np.asarray(Image.open(path).convert("RGB"))]
    planes = [rgb[0::2, 0::2, 0], rgb[0::2, 1::2, 1], rgb[1::2, 0::2, 1], rgb[1::2, 1::2, 2]]
    if electrons:
        planes = [rng.poisson(p * electrons) / electrons for p in planes]
    return [np.floor(np.clip(BLACK + p * 239, 0, 255)) for p in planes]


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out", type=pathlib.Path)
    p.add_argument("kind", choices=("stills", "planes"))
    p.add_argument("inputs", nargs="+")
    p.add_argument("--quality", type=int, default=90)
    p.add_argument("--closed", action="store_true")
    p.add_argument("--electrons", type=float, default=0)
    a = p.parse_args()
    rng = np.random.default_rng(1)
    rows = []
    if a.kind == "stills":
        for f in a.inputs:
            rows.append((f, *compare(from_still(pathlib.Path(f), a.electrons, rng), a.quality, a.closed)))
    else:
        d = pathlib.Path(a.inputs[0])
        for n in a.inputs[1:]:
            planes = [np.asarray(Image.open(d / f"{n}_{c}.jpg")).astype(float) for c in ("R", "Gr", "Gb", "B")]
            rows.append((f"{d}/{n}", *compare(planes, a.quality, a.closed)))
    with a.out.open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["image", "plain_bytes", "plain_psnr", "diff_bytes_same_psnr", "ratio", "a", "b", "clipped"])
        w.writerows(rows)
    v = np.array([r[1:] for r in rows], float)
    print(f"n={len(v)} plain {np.median(v[:, 0]) / 1e6:.2f} MB at {np.median(v[:, 1]):.1f} dB; differences "
          f"{np.nanmedian(v[:, 2]) / 1e6:.2f} MB at the same; ratio median {np.nanmedian(v[:, 3]):.2f} "
          f"(from {np.nanmin(v[:, 3]):.2f} to {np.nanmax(v[:, 3]):.2f})")


if __name__ == "__main__":
    main()
