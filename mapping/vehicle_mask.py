"""Masks for the parts of the vehicle a campod sees, from a flight's own stills.

Over the airborne stills of a window, the ground moves through the frame while anything fixed to
the vehicle stays put. Per pod, at a quarter of full resolution: the per-pixel median and median
absolute deviation (MAD) over every `--every`-th still. A pixel is the vehicle where the median sits
well below or above the median level of its ring about the frame centre (`--dark`, `--bright`;
`--rings` rings out to the corners, so the lens's darker corners are not read as an object) and the
MAD is low (under `--mad-factor` times its ring's median MAD); components under `--min-area` px are dropped
and the rest grown by `--grow` px for vibration. The thresholds were set by eye on campod-se of
2026-12-06-four-no-cap (a ribbon-cable loop and a bracket); check the overlay before trusting a
mask on another flight or mount.

Writes, per pod with anything found, `campod-<pod>.png` at full resolution (black is the vehicle,
which ODM ignores: an image's mask is `<image stem>_mask.<ext>` beside it), and for every pod
`campod-<pod>-overlay.jpg` and `mask.json` (inputs, thresholds, masked fraction).

usage, from the repo root: python3 -m mapping.vehicle_mask <flight dir> <out dir> --fc-window 320-635
    [--pods ne,nw,se] [--map-from se=ne]
"""

from __future__ import annotations

import argparse
import json
import subprocess
from pathlib import Path

import cv2
import numpy as np

from mapping import flight_priors as fp


def pod_stills(D: Path, pod: str, fc_bin: str, window: tuple[float, float], map_from: dict[str, str]) -> list[Path]:
    """A pod's stills exposed inside the FC-time window, placed on FC time as flight_priors does."""
    node = f"campod-{pod}"
    sess = next(d for d in sorted((D / "captures" / node).iterdir()) if any(d.glob("*.jpg")))
    src = f"campod-{map_from[pod]}" if pod in map_from else node
    src_sess = next(d for d in sorted((D / "captures" / src).iterdir()) if any(d.glob("*.jpg")))
    fmap = fp.cj.load_fc_map(D / "derived", fc_bin, src, src_sess.name)
    out = []
    for jpg in sorted(sess.glob("*.jpg")):
        t = float(fmap.to_fc(json.loads(jpg.with_suffix(".json").read_text())["exposure_wall_ns"] / 1e9))
        if window[0] <= t < window[1]:
            out.append(jpg)
    return out


def radial_median(img: np.ndarray, rings: int) -> np.ndarray:
    """Each pixel's value replaced by the median over its ring: `rings` equal steps of distance from
    the frame centre, out to the corners."""
    h, w = img.shape
    yy, xx = np.mgrid[0:h, 0:w]
    r = np.hypot(yy - (h - 1) / 2, xx - (w - 1) / 2)
    idx = np.minimum((r / r.max() * rings).astype(int), rings - 1)
    meds = np.array([np.median(img[idx == i]) for i in range(rings)])
    return meds[idx]


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("flight", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--fc-window", required=True, help="start-end, FC seconds: airborne stills to use")
    ap.add_argument("--pods", default="ne,nw,se")
    ap.add_argument("--map-from", default="", help="as flight_priors: pod=other for a pod with no PPS edges")
    ap.add_argument("--every", type=int, default=4)
    ap.add_argument("--dark", type=float, default=35.0)
    ap.add_argument("--bright", type=float, default=45.0)
    ap.add_argument("--mad-factor", type=float, default=2.0)
    ap.add_argument("--min-area", type=int, default=30)
    ap.add_argument("--grow", type=int, default=9)
    ap.add_argument("--rings", type=int, default=24, help="rings about the frame centre for the level a pixel is judged against")
    a = ap.parse_args()
    D = a.flight
    fc_bin = next(iter(sorted(list(D.glob("*.bin")) + list((D / "fc").glob("*.bin"))))).name
    window = tuple(map(float, a.fc_window.split("-")))
    map_from = dict(kv.split("=") for kv in a.map_from.split(",") if kv)
    a.out.mkdir(parents=True, exist_ok=True)
    report = {"flight": D.name, "fc_window_s": window, "every": a.every, "thresholds": {
        "dark": a.dark, "bright": a.bright, "mad_factor": a.mad_factor, "min_area_quarter_px": a.min_area, "grow_quarter_px": a.grow, "rings": a.rings},
        "coordinator_git_sha": subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip(), "pods": {}}
    for pod in [p for p in a.pods.split(",") if p]:
        fs = pod_stills(D, pod, fc_bin, window, map_from)[::a.every]
        stack = np.stack([cv2.imread(str(f), cv2.IMREAD_REDUCED_GRAYSCALE_4).astype(np.float32) for f in fs])
        med = np.median(stack, 0)
        mad = np.median(np.abs(stack - med), 0)
        level, spread = float(np.median(med)), float(np.median(mad))
        # Each pixel against its own ring about the frame centre, not the whole frame: the lens is
        # darker and steadier toward the corners, which the frame-wide level read as a fixed dark object.
        ring_level, ring_spread = radial_median(med, a.rings), radial_median(mad, a.rings)
        obj = ((med < ring_level - a.dark) | (med > ring_level + a.bright)) & (mad < a.mad_factor * ring_spread)
        n, lab, stats, _ = cv2.connectedComponentsWithStats(obj.astype(np.uint8), 8)
        keep = np.isin(lab, [i for i in range(1, n) if stats[i, cv2.CC_STAT_AREA] >= a.min_area]).astype(np.uint8)
        keep = cv2.dilate(keep, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (a.grow, a.grow)))
        h, w = cv2.imread(str(fs[0]), cv2.IMREAD_REDUCED_GRAYSCALE_2).shape
        full = cv2.resize(keep, (w * 2, h * 2), interpolation=cv2.INTER_NEAREST)
        frac = float((full > 0).mean())
        if frac > 0:
            cv2.imwrite(str(a.out / f"campod-{pod}.png"), np.where(full > 0, 0, 255).astype(np.uint8))
        over = cv2.cvtColor(med.astype(np.uint8), cv2.COLOR_GRAY2BGR)
        over[keep > 0] = (0.4 * over[keep > 0] + [0, 0, 150]).astype(np.uint8)
        cv2.imwrite(str(a.out / f"campod-{pod}-overlay.jpg"), over)
        report["pods"][f"campod-{pod}"] = {"stills": len(fs), "median_level": level, "median_mad": spread,
                                           "masked_fraction": round(frac, 4), "mask": f"campod-{pod}.png" if frac > 0 else None}
        print(f"campod-{pod}: {len(fs)} stills, masked {frac:.2%}")
    (a.out / "mask.json").write_text(json.dumps(report, indent=1))


if __name__ == "__main__":
    main()
