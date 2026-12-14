"""Per-camera position priors for a flight's campod stills, as ODM's `geo.txt`.

For each still:

- **When:** the middle of the still's readout. Its sidecar's `exposure_wall_ns` is the first row's
  exposure start (`docs/flight-data-interpretation.md`); the pose is taken `--readout-s` / 2 plus half
  the exposure later, the instant ODM's rolling-shutter correction treats a pose as belonging to
  (`opensfm/actions/rs_correct.py`: rows are offset from the middle row). Put on FC time (TimeUS)
  through the flight's `derived/time-sync-fc-map.csv` (`clock_join.load_fc_map`), the map
  time-sync.ipynb builds from the PPS edges both sides logged. That places the still between two of
  the FC's `CAM` rows, one per edge; the pods expose at a fixed point in each second.
- **Where the vehicle was:** the FC's EKF pose at that instant, from its own time-stamped streams:
  position from `POS` (`Lat`/`Lng`/`Alt`) and attitude from `XKF1` core 0 (`Roll`/`Pitch`/`Yaw`), both
  about 25 Hz, interpolated linearly and by slerp. Not the `CAM` rows' pose: ArduPilot 4.7.3 stamps a
  `CAM` row with the pulse's time but reads the AHRS when its 50 Hz camera task next runs
  (`AP_Camera_Backend::check_feedback`), 0-20 ms later; against `POS` on 2026-12-13-map-attempt-2 the
  rows' positions are a median 10 ms late, spread evenly over 0-20 ms. The `CAM` rows still decide
  which stills get a prior: a still outside a run of PPS edges about a second apart is left out and
  counted.
- **Where the camera was:** that position + R(attitude) . camera offset, in metres FRD from the FC
  origin. Camera offsets come from a rig config's mounts (`sim/configs/as-built.yaml` by default: FLU,
  converted to FRD); those are the model's values, not a measurement of where the optical centres
  sit, and `priors.json` says so.
- **Accuracy:** the receiver's `GPA` HAcc / VAcc at the nearest row on `TimeUS`.
- **Velocity:** the EKF's (`XKF1` core 0, VN/VE/VD, about 25 Hz) at that instant, as east, north, up.
  `stills-meta.json` carries it per still as the XMP tags ODM reads for a still's speed
  (`drone-dji:FlightXSpeed` north, `FlightYSpeed` east, `FlightZSpeed` up: ODM makes `[Y, X, Z]` of
  them and moves the topocentric camera centre by it, `opendm/photo.py` and `rs_correct.py`), for the
  ODM step to write into its copies of the stills.
- **Which stills:** every still of the named pods, or with `--stills` only those named in the file
  (the choice is made elsewhere, e.g. `select-stills.ipynb`); `geo.txt` lists exactly the stills kept.

usage, from the repo root: python3 -m mapping.flight_priors <flight dir> <out dir> [--pods ne,nw,se]
    [--rig CONFIG] [--fc-bin NAME] [--map-from se=ne] [--stills FILE] [--readout-s 0.0681]

Writes `geo.txt` (EPSG:4326; image lon lat alt, no angles, h v accuracy), `priors.json` (per still:
session, exposure wall time, the pose's FC time `fc_s` and the first row's `fc_first_row_s`, distance
to the nearest paired PPS edge, the lever arm applied, accuracy, velocity; and the inputs' SHA-256s),
and `stills-meta.json` (per still, the XMP tags to write).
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

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "analysis"))
import clock_join as cj  # noqa: E402
from ardupilot_log import parse_log  # noqa: E402


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def rig_offsets_frd(config: Path) -> dict[str, np.ndarray]:
    """Mount positions from a mapping sim rig config (FLU, metres) as FRD, keyed by camera name."""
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


class CamTrack:
    """The FC's pose at each PPS edge, from its `CAM` rows, and the pose between two edges."""

    MAX_EDGE_GAP_S = 1.5  # edges are a second apart; a longer gap is a missed edge

    def __init__(self, cam):
        cam = cam.sort_values("TimeUS")
        cam = cam[(cam.Lat != 0) | (cam.Lng != 0)]  # rows before the EKF has a position carry zeros
        assert len(cam) >= 2, "fewer than two CAM rows with a position"
        self.t = cam.TimeUS.to_numpy(float) / 1e6
        self.lla = cam[["Lat", "Lng", "Alt"]].to_numpy(float)
        self.attitude = Slerp(self.t, Rotation.from_euler("ZYX", cam[["Y", "P", "R"]].to_numpy(float), degrees=True))

    def pose(self, t: float) -> tuple[np.ndarray, Rotation, float] | None:
        """(lat, lon, alt), body-to-NED attitude and the fraction of the way from the earlier edge,
        at FC time t (s); None outside a run of edges or across a missed one."""
        i = int(np.searchsorted(self.t, t))
        if not np.isfinite(t) or i == 0 or i == len(self.t) or self.t[i] - self.t[i - 1] > self.MAX_EDGE_GAP_S:
            return None
        w = (t - self.t[i - 1]) / (self.t[i] - self.t[i - 1])
        return self.lla[i - 1] + w * (self.lla[i] - self.lla[i - 1]), self.attitude(t), float(w)


class FcTrack:
    """The FC's EKF pose at any FC time, from `POS` (position) and `XKF1` core 0 (attitude)."""

    MAX_GAP_S = 0.2  # both stream at about 25 Hz

    def __init__(self, pos, xkf1):
        pos = pos.sort_values("TimeUS")
        pos = pos[(pos.Lat != 0) | (pos.Lng != 0)]
        xk = xkf1[xkf1.C == 0].sort_values("TimeUS")
        assert len(pos) >= 2 and len(xk) >= 2, "too few POS or XKF1 rows"
        self.tp = pos.TimeUS.to_numpy(float) / 1e6
        self.lla = pos[["Lat", "Lng", "Alt"]].to_numpy(float)
        self.ta = xk.TimeUS.to_numpy(float) / 1e6
        self.attitude = Slerp(self.ta, Rotation.from_euler("ZYX", xk[["Yaw", "Pitch", "Roll"]].to_numpy(float), degrees=True))

    def pose(self, t: float) -> tuple[np.ndarray, Rotation] | None:
        """(lat, lon, alt) and body-to-NED attitude at FC time t (s); None where either stream has
        no sample within MAX_GAP_S on both sides."""
        for tt in (self.tp, self.ta):
            i = int(np.searchsorted(tt, t))
            if not np.isfinite(t) or i == 0 or i == len(tt) or tt[i] - tt[i - 1] > self.MAX_GAP_S:
                return None
        lla = np.array([np.interp(t, self.tp, self.lla[:, j]) for j in range(3)])
        return lla, self.attitude(t)


def camera_position(lla: np.ndarray, attitude: Rotation, offset_frd: np.ndarray) -> tuple[tuple[float, float, float], np.ndarray]:
    """The camera's (lat, lon, alt), and the lever arm in NED, from the FC origin's position, its
    attitude and the camera's offset from it in FRD."""
    lever_ned = attitude.apply(offset_frd)
    return ned_to_lla(*lla, lever_ned), lever_ned


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("flight", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--pods", default="", help="comma-separated corners (ne,nw,se,sw); default every pod with stills")
    ap.add_argument("--rig", type=Path, default=Path(__file__).parent / "sim" / "configs" / "as-built.yaml")
    ap.add_argument("--fc-bin", default="", help="the FC log's file name; default the one .bin at the flight root or under fc/")
    ap.add_argument("--map-from", default="", help="pod=other,...: place a pod's stills through another pod's map, "
                    "for a pod the map has no edges for; recorded in priors.json")
    ap.add_argument("--stills", type=Path, default=None,
                    help="a file of still names, one per line: only these (a selection made elsewhere, e.g. select-stills.ipynb)")
    ap.add_argument("--readout-s", type=float, default=0.0681,
                    help="first row to last; 68.1 ms for the campod sensor (analysis/image-quality-experiments.md)")
    a = ap.parse_args()
    map_from = dict(kv.split("=") for kv in a.map_from.split(",") if kv)
    only = {s.strip() for s in a.stills.read_text().splitlines() if s.strip()} if a.stills else None

    D = a.flight
    bins = [Path(a.fc_bin)] if a.fc_bin else sorted(list(D.glob("*.bin")) + list((D / "fc").glob("*.bin")))
    assert len(bins) == 1, f"expected one FC log, found {[b.name for b in bins]}; name it with --fc-bin"
    fc_bin = bins[0] if bins[0].is_absolute() or bins[0].exists() else D / bins[0]

    F, _, _ = parse_log(fc_bin, ["CAM", "GPA", "XKF1", "POS"])
    edges = CamTrack(F["CAM"])
    fc = FcTrack(F["POS"], F["XKF1"])
    xk = F["XKF1"]
    xk = xk[xk.C == 0].sort_values("TimeUS")
    xk_t = xk.TimeUS.to_numpy(float) / 1e6
    vel_enu = lambda t: [round(float(np.interp(t, xk_t, xk[c].to_numpy(float))) * k, 3) for c, k in (("VE", 1), ("VN", 1), ("VD", -1))]
    gpa = F["GPA"]
    gpa = gpa[gpa.I == 0].sort_values("TimeUS")
    gpa_t = gpa.TimeUS.to_numpy(float) / 1e6
    acc_at = lambda t: gpa.iloc[int(np.argmin(np.abs(gpa_t - t)))][["HAcc", "VAcc"]].to_numpy(float)
    cams = rig_offsets_frd(a.rig)

    pods = [p.strip() for p in a.pods.split(",") if p.strip()] or \
        sorted(d.name.split("-", 1)[1] for d in (D / "captures").glob("campod-*") if any(d.glob("*/*.jpg")))
    lines, records, skipped, meta = ["EPSG:4326"], [], {}, {}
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
            if only is not None and jpg.name not in only:
                continue
            side = json.loads(jpg.with_suffix(".json").read_text())
            wall = side["exposure_wall_ns"] / 1e9
            t_first = float(fmap.to_fc(wall))
            t = t_first + a.readout_s / 2 + side["exposure_us"] / 2e6
            on_edges, pose = edges.pose(t), fc.pose(t)
            if on_edges is None or pose is None:
                skipped[pod] = skipped.get(pod, 0) + 1
                continue
            w = on_edges[2]
            lla, attitude = pose
            (lat, lon, alt), lever_ned = camera_position(lla, attitude, cams[pod])
            h, v = acc_at(t)
            lines.append(f"{jpg.name} {lon:.9f} {lat:.9f} {alt:.3f} nan nan nan {h:g} {v:g}")
            v_enu = vel_enu(t)
            meta[jpg.name] = {"xmp": {"drone-dji:FlightXSpeed": v_enu[1], "drone-dji:FlightYSpeed": v_enu[0],
                                      "drone-dji:FlightZSpeed": v_enu[2]}}
            records.append({"image": jpg.name, "session": sess.name, "exposure_wall_s": wall, "fc_s": t,
                            "fc_first_row_s": t_first, "velocity_enu_m_s": v_enu,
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
        "map_from": {f"campod-{k}": f"campod-{v}" for k, v in map_from.items()}, "pods": pods,
        "stills_list": None if a.stills is None else {"file": str(a.stills), "sha256": sha256(a.stills), "names": len(only)},
        "pose_time": {"rule": "first row's exposure start + readout_s / 2 + exposure / 2", "readout_s": a.readout_s},
        "pose_source": {"position": "POS", "attitude": "XKF1 core 0", "edges": "CAM (which stills get a prior)"},
        "skipped_outside_map_or_log": skipped, "stills": records,
    }, indent=1))
    (a.out / "stills-meta.json").write_text(json.dumps({
        "note": "XMP tags for ODM: FlightXSpeed north, FlightYSpeed east, FlightZSpeed up (m/s), the EKF's at fc_s",
        "stills": meta}, indent=1))
    print(f"{len(records)} priors written, skipped {skipped}")


if __name__ == "__main__":
    main()
