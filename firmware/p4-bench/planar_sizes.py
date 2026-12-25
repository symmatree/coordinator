#!/usr/bin/env python3
"""How big a frame is as four grayscale JPEGs, from campod stills of real flights.

    planar_sizes.py out.csv <flight>/captures/campod-*  [--per-pod 30] [--quality 90]

Each still is sampled back into its RGGB mosaic and each Bayer plane encoded, as
../p4-jpeg-bench/make_mosaic.py does, and again with the still's gamma undone and a black level of 16
added, which is nearer what the P4 encodes (the top 8 bits of linear RAW10). The stills are already
demosaiced, smoothed and compressed, so both leave out sensor noise. Stills are taken evenly
from the middle two thirds of each pod's captures.
"""

import argparse
import concurrent.futures
import csv
import io
import pathlib

import numpy as np
from PIL import Image

V = np.arange(256) / 255.0
LINEAR = np.where(V <= 0.04045, V / 12.92, ((V + 0.055) / 1.055) ** 2.4)
TO_LINEAR = np.clip(16 + LINEAR * 239 + 0.5, 0, 255).astype(np.uint8)


def encoded(plane: np.ndarray, quality: int) -> int:
    b = io.BytesIO()
    Image.fromarray(plane).save(b, "JPEG", quality=quality)
    return b.tell()


def sizes(path: pathlib.Path, quality: int) -> tuple | None:
    a = np.asarray(Image.open(path).convert("RGB"))
    if a.shape[:2] != (2592, 4608):
        return None
    planes = [a[0::2, 0::2, 0], a[0::2, 1::2, 1], a[1::2, 0::2, 1], a[1::2, 1::2, 2]]
    return (path, path.stat().st_size, sum(encoded(p.copy(), quality) for p in planes),
            sum(encoded(TO_LINEAR[p], quality) for p in planes))


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out", type=pathlib.Path)
    p.add_argument("pods", nargs="+", type=pathlib.Path)
    p.add_argument("--per-pod", type=int, default=30)
    p.add_argument("--quality", type=int, default=90)
    a = p.parse_args()
    files = []
    for pod in a.pods:
        stills = sorted(pod.rglob("*.jpg"))
        stills = stills[len(stills) // 6 : len(stills) * 5 // 6]
        files += stills[:: max(1, len(stills) // a.per_pod)][: a.per_pod]
    with concurrent.futures.ProcessPoolExecutor(8) as ex:
        rows = [r for r in ex.map(sizes, files, [a.quality] * len(files)) if r]
    with a.out.open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["still", "still_bytes", "planes_bytes", "planes_linear_bytes"])
        w.writerows(rows)
    for i, name in ((2, "planes"), (3, "planes, linear"), (1, "the still")):
        v = np.array([r[i] for r in rows]) / 1e6
        print(f"{name:15s} n={len(v)} median {np.median(v):.2f} p95 {np.percentile(v, 95):.2f} max {v.max():.2f} MB")


if __name__ == "__main__":
    main()
