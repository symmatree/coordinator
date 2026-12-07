"""Per-camera position priors for a flight's campod stills, as ODM's `geo.txt`.

For each still:

- **When:** its sidecar's `exposure_wall_ns`, put on FC time (TimeUS) through the flight's
  `derived/time-sync-fc-map.csv` (`clock_join.load_fc_map`), the map time-sync.ipynb builds from the
  PPS edges both sides logged. That places the still between two of the FC's `CAM` rows, one per
  edge; the pods expose at a fixed point in each second.
- **Where the vehicle was:** the FC's own pose at those two edges, from the `CAM` rows: the EKF's
  `Lat`/`Lng`/`Alt` and `R`/`P`/`Y`, which the FC computes with its own time and antenna
  corrections. Position is interpolated linearly between the two and attitude by slerp; within one
  second the FC clock's rate error does not matter. A still outside a run of edges about a second
  apart is left out and counted.
- **Where the camera was:** that position + R(attitude) . camera offset, in metres FRD from the FC
  origin. Camera offsets come from a rig config's mounts (`configs/as-built.yaml` by default: FLU,
  converted to FRD); those are the model's values, not a measurement of where the optical centres
  sit, and `priors.json` says so.
- **Accuracy:** the receiver's `GPA` HAcc / VAcc at the nearest row on `TimeUS`.

usage: flight_priors.py <flight dir> <out dir> [--pods ne,nw,se] [--rig CONFIG] [--fc-bin NAME]

Writes `geo.txt` (EPSG:4326; image lon lat alt, no angles, h v accuracy) and `priors.json` (per
still: session, exposure wall and FC time, distance to the nearest paired PPS edge, the lever arm
applied, accuracy; and the inputs' SHA-256s).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
from pathlib import Path

import numpy as np
import yaml
from scipy.spatial.transform import Rotation, Slerp

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import clock_join as cj  # noqa: E402
from ardupilot_log import parse_log  # noqa: E402


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def rig_offsets_frd(config: Path) -> dict[str, np.ndarray]:
    """Mount positions from a mapping_sim rig config (FLU, metres) as FRD, keyed by camera name."""
    cfg = yaml.safe_load(config.read_text())
    out = {}
    for m in cfg["rig"]["cameras"]:
        x, y, z = m["position_m"]
        out[m["name"]] = np.array([x, -y, -z], dtype=float)
    return out


def ned_to_lla(lat: float, lon: float, alt: float, ned: np.ndarray) -> tuple[float, float, float]:
    """A small NED offset applied to a WGS84 position (local radii of curvature)."""
    a, e2 = 6378137.0, 6.69437999014e-3
    s = math.sin(math.radians(lat))
    n_rad = a / math.sqrt(1 - e2 * s * s)
    m_rad = a * (1 - e2) / (1 - e2 * s * s) ** 1.5
    return (lat + math.degrees(ned[0] / m_rad),
            lon + math.degrees(ned[1] / (n_rad * math.cos(math.radians(lat)))),
            alt - ned[2])


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("flight", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--pods", default="", help="comma-separated corners (ne,nw,se,sw); default every pod with stills")
    ap.add_argument("--rig", type=Path, default=Path(__file__).parent / "configs" / "as-built.yaml")
    ap.add_argument("--fc-bin", default="", help="the FC log's file name; default the one .bin at the flight root or under fc/")
    ap.add_argument("--map-from", default="", help="pod=other,...: place a pod's stills through another pod's map, "
                    "for a pod the map has no edges for; recorded in priors.json")
    a = ap.parse_args()
    map_from = dict(kv.split("=") for kv in a.map_from.split(",") if kv)

    D = a.flight
    bins = [Path(a.fc_bin)] if a.fc_bin else sorted(list(D.glob("*.bin")) + list((D / "fc").glob("*.bin")))
    assert len(bins) == 1, f"expected one FC log, found {[b.name for b in bins]}; name it with --fc-bin"
    fc_bin = bins[0] if bins[0].is_absolute() or bins[0].exists() else D / bins[0]

    F, _, _ = parse_log(fc_bin, ["CAM", "GPA"])
    cam = F["CAM"].sort_values("TimeUS")
    cam = cam[(cam.Lat != 0) | (cam.Lng != 0)]  # rows before the EKF has a position carry zeros
    assert len(cam) >= 2, "fewer than two CAM rows with a position"
    edge_t = cam.TimeUS.to_numpy(float) / 1e6
    edge_lla = cam[["Lat", "Lng", "Alt"]].to_numpy(float)
    edge_r = Slerp(edge_t, Rotation.from_euler("ZYX", cam[["Y", "P", "R"]].to_numpy(float), degrees=True))
    gpa = F["GPA"]
    gpa = gpa[gpa.I == 0].sort_values("TimeUS")
    gpa_t = gpa.TimeUS.to_numpy(float) / 1e6
    acc_at = lambda t: gpa.iloc[int(np.argmin(np.abs(gpa_t - t)))][["HAcc", "VAcc"]].to_numpy(float)
    cams = rig_offsets_frd(a.rig)

    pods = [p.strip() for p in a.pods.split(",") if p.strip()] or \
        sorted(d.name.split("-", 1)[1] for d in (D / "captures").glob("campod-*") if any(d.glob("*/*.jpg")))
    lines, records, skipped = ["EPSG:4326"], [], {}
    for pod in pods:
        node = f"campod-{pod}"
        sessions = sorted(d for d in (D / "captures" / node).iterdir() if any(d.glob("*.jpg")))
        assert len(sessions) == 1, f"{node}: {len(sessions)} sessions with stills; this tool takes one"
        sess = sessions[0]
        if pod in map_from:
            other = f"campod-{map_from[pod]}"
            other_sess = sorted(d for d in (D / "captures" / other).iterdir() if any(d.glob("*.jpg")))[0]
            fmap = cj.load_fc_map(D / "derived", fc_bin.name, other, other_sess.name)
        else:
            fmap = cj.load_fc_map(D / "derived", fc_bin.name, node, sess.name)
        for jpg in sorted(sess.glob("*.jpg")):
            side = json.loads(jpg.with_suffix(".json").read_text())
            wall = side["exposure_wall_ns"] / 1e9
            t = float(fmap.to_fc(wall))
            i = int(np.searchsorted(edge_t, t))
            # Inside a run of edges about a second apart; past the ends, or across a missed edge, no prior.
            if not np.isfinite(t) or i == 0 or i == len(edge_t) or edge_t[i] - edge_t[i - 1] > 1.5:
                skipped[pod] = skipped.get(pod, 0) + 1
                continue
            w = (t - edge_t[i - 1]) / (edge_t[i] - edge_t[i - 1])
            lat, lon, alt = edge_lla[i - 1] + w * (edge_lla[i] - edge_lla[i - 1])
            lever_ned = edge_r(t).apply(cams[pod])
            lat, lon, alt = ned_to_lla(lat, lon, alt, lever_ned)
            h, v = acc_at(t)
            lines.append(f"{jpg.name} {lon:.9f} {lat:.9f} {alt:.3f} nan nan nan {h:g} {v:g}")
            records.append({"image": jpg.name, "session": sess.name, "exposure_wall_s": wall, "fc_s": t,
                            "fraction_of_edge_interval": round(float(w), 4),
                            "gap_to_pps_edge_s": float(fmap.gap_s(np.array([wall]))[0]),
                            "lever_ned_m": [round(float(x), 4) for x in lever_ned], "h_acc_m": float(h), "v_acc_m": float(v)})

    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / "geo.txt").write_text("\n".join(lines) + "\n")
    (a.out / "priors.json").write_text(json.dumps({
        "flight": D.name, "fc_log": {"name": fc_bin.name, "sha256": sha256(fc_bin)},
        "time_map": {"file": cj.MAP_FILE, "sha256": sha256(D / "derived" / cj.MAP_FILE)},
        "rig": {"file": str(a.rig), "sha256": sha256(a.rig),
                "note": "camera offsets are the rig model's values, not a measurement of the optical centres"},
        "cameras_frd_m": {k: v.tolist() for k, v in cams.items()},
        "map_from": {f"campod-{k}": f"campod-{v}" for k, v in map_from.items()}, "pods": pods, "skipped_outside_map_or_log": skipped, "stills": records,
    }, indent=1))
    print(f"{len(records)} priors written, skipped {skipped}")


if __name__ == "__main__":
    main()
