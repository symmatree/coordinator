"""A calibration flight's pattern on synthetic observations: what `rig_calibration.adjust` recovers.

    python3 -m mapping.calibration_sim <out.json> [--seeds 20] [--height 3] [--no-box] ...

No images: ground points with known positions are projected through a known rig and lens from the
poses the pattern flies, with noise, and the rig fit is run on them from a perturbed start. Over many
seeds this says which quantities the pattern pins and how well, before the flight
(`mapping/calibration-flight.md`, "Evidence and next test"). It tests our solver, not OpenSfM's.

**The truth.** Mounts from `rigs/rekon10.yaml`; each pod's lens from `lenses/<pod>.yaml`.

**The site,** in metres east and north of the walkway/driveway junction, flat ground: the walkway
1 m wide to (18, -21), the driveway 3 m wide to (-9, -29) (`calibration-flight.md`, "The site"), and
sparser points on the ground around them out to `--radius`. Densities are parameters, not measured.

**The pattern.** Stationary stills only. A stepped rotation (36 headings, 10 deg apart) at each
position in `--rotations`; with the box, stops at its corners and midpoints at a fixed heading.
`--stills-per-hold` captures per heading or stop (about 4.7 s still per hold at 1 Hz).

**Noise.** The vehicle's true pose at each capture wanders about the commanded one (wind); the FC's
estimate of it is the truth plus a bias for the whole flight and noise per capture; pixels get
Gaussian noise.

Writes a JSON report: per seed and summarised, each pod's mount error (absolute, and relative to the
others), lever-arm error, lens error as r(theta) in pixels at several angles off axis, and how many
observations fell in each band of angle.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import time
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
import yaml
from scipy.spatial.transform import Rotation

from mapping import lens_calibration as lc
from mapping import rig_calibration as rc
from mapping.lens import KannalaBrandt
from mapping.sim.rig import attitude_flu_enu, mount_rotation

HERE = Path(__file__).parent
PODS = ["ne", "nw", "se", "sw"]
ANGLES_DEG = [20, 40, 50, 60, 65, 70]


@dataclass
class Pattern:
    height_m: float = 3.0
    rotations: list = field(default_factory=lambda: [(0.0, 0.0)])  # (E, N) of each stepped rotation
    box: bool = True
    box_corners: list = field(default_factory=lambda: [(0.0, 0.0), (8.0, -8.0), (0.0, -16.0), (-8.0, -8.0)])
    box_heading_deg: float = 0.0
    stills_per_hold: int = 4


@dataclass
class Noise:
    pixel_sd: float = 0.5
    wander_pos_m: float = 0.05  # true position about the commanded one, per capture
    wander_rp_deg: float = 1.0  # true roll and pitch, per capture
    wander_yaw_deg: float = 0.3
    fc_bias_rp_deg: float = 0.2  # FC attitude error, constant over the flight
    fc_bias_yaw_deg: float = 2.0
    fc_noise_rp_deg: float = 0.1  # FC attitude error, per capture
    fc_noise_yaw_deg: float = 0.3
    fc_pos_h_m: float = 0.02  # FC position error per capture (RTK fixed)
    fc_pos_v_m: float = 0.03
    point_start_m: float = 0.05  # the fit starts each point this far out
    rig_start_deg: float = 2.0  # and each mount this far out about its optical axis
    rig_start_m: float = 0.02
    focal_start: float = 0.03  # and each lens's focal length this fraction out, distortion zero


@dataclass
class Site:
    walkway_density: float = 30.0  # points per square metre
    driveway_density: float = 30.0
    ground_density: float = 1.0
    radius_m: float = 40.0
    max_off_axis_deg: float = 80.0  # an observation is kept inside the frame and inside this


def truth_rig() -> tuple[np.ndarray, np.ndarray]:
    cams = {c["name"]: c for c in yaml.safe_load((HERE / "rigs" / "rekon10.yaml").read_text())["rig"]["cameras"]}
    R = np.stack([mount_rotation(cams[p]["azimuth_deg"], cams[p]["depression_deg"], cams[p]["roll_deg"]) for p in PODS])
    t = np.array([cams[p]["position_m"] for p in PODS], float)
    return R, t


def truth_lenses() -> list[KannalaBrandt]:
    return [lc.camera_lens(yaml.safe_load((HERE / "lenses" / f"{p}.yaml").read_text())["camera"]) for p in PODS]


def site_points(site: Site, rng: np.random.Generator) -> np.ndarray:
    def strip(a, b, width, density):
        a, b = np.array(a, float), np.array(b, float)
        length = np.linalg.norm(b - a)
        n = rng.poisson(density * length * width)
        u = rng.uniform(0, 1, n)[:, None]
        side = np.array([-(b - a)[1], (b - a)[0]]) / length
        return a + u * (b - a) + rng.uniform(-width / 2, width / 2, n)[:, None] * side

    walk = strip((0, 0), (18, -21), 1.0, site.walkway_density)
    drive = strip((0, 0), (-9, -29), 3.0, site.driveway_density)
    n = rng.poisson(site.ground_density * np.pi * site.radius_m ** 2)
    r = site.radius_m * np.sqrt(rng.uniform(0, 1, n))
    a = rng.uniform(0, 2 * np.pi, n)
    ground = np.column_stack([r * np.cos(a), r * np.sin(a)])
    xy = np.vstack([walk, drive, ground])
    return np.column_stack([xy, rng.normal(0, 0.02, len(xy))])


def poses(pattern: Pattern) -> list[tuple[float, float, float]]:
    """Commanded (E, N, yaw) per capture."""
    out = []
    for e, n in pattern.rotations:
        for yaw in range(0, 360, 10):
            out += [(e, n, float(yaw))] * pattern.stills_per_hold
    if pattern.box:
        c = [np.array(p, float) for p in pattern.box_corners]
        stops = []
        for i in range(len(c)):
            stops += [c[i], (c[i] + c[(i + 1) % len(c)]) / 2]
        for s in stops:
            out += [(s[0], s[1], pattern.box_heading_deg)] * pattern.stills_per_hold
    return out


def simulate(pattern: Pattern, noise: Noise, site: Site, seed: int):
    rng = np.random.default_rng(seed)
    R_bc, t_b = truth_rig()
    lenses = truth_lenses()
    pts = site_points(site, rng)
    cmd = poses(pattern)
    fc_bias = Rotation.from_euler("xyz", rng.normal(0, [noise.fc_bias_rp_deg, noise.fc_bias_rp_deg, noise.fc_bias_yaw_deg]),
                                  degrees=True).as_matrix()
    shots, scap, scam, Rwb_fc, pwb_fc = [], [], [], [], []
    o_shot, o_pt, o_uv, o_th = [], [], [], []
    for ci, (e, n, yaw) in enumerate(cmd):
        ro, pi = rng.normal(0, noise.wander_rp_deg, 2)
        Rwb = attitude_flu_enu(ro, pi, yaw + rng.normal(0, noise.wander_yaw_deg))
        pwb = np.array([e, n, pattern.height_m]) + rng.normal(0, noise.wander_pos_m, 3)
        err = fc_bias @ Rotation.from_euler("xyz", rng.normal(0, [noise.fc_noise_rp_deg, noise.fc_noise_rp_deg,
                                                                    noise.fc_noise_yaw_deg]), degrees=True).as_matrix()
        perr = rng.normal(0, [noise.fc_pos_h_m, noise.fc_pos_h_m, noise.fc_pos_v_m])
        for k, lens in enumerate(lenses):
            R_cw = (Rwb @ R_bc[k]).T
            ray = (pts - (pwb + Rwb @ t_b[k])) @ R_cw.T
            th = np.arctan2(np.hypot(ray[:, 0], ray[:, 1]), ray[:, 2])
            ok = th < np.radians(site.max_off_axis_deg)
            uv = np.full((len(pts), 2), np.nan)
            uv[ok] = lens.project(ray[ok])
            ok &= (uv[:, 0] > 0) & (uv[:, 0] < lens.width) & (uv[:, 1] > 0) & (uv[:, 1] < lens.height)
            s = len(shots)
            shots.append(f"campod-{PODS[k]}_{ci:08d}_x.jpg"); scap.append(ci); scam.append(k)
            Rwb_fc.append(Rwb @ err); pwb_fc.append(pwb + perr)
            o_shot += [s] * int(ok.sum()); o_pt += list(np.flatnonzero(ok)); o_th.append(th[ok])
            o_uv.append(uv[ok] + rng.normal(0, noise.pixel_sd, (int(ok.sum()), 2)))
    o_shot, o_pt, o_uv, o_th = np.array(o_shot), np.array(o_pt), np.concatenate(o_uv), np.concatenate(o_th)
    seen = np.bincount(o_pt, minlength=len(pts)) >= 2
    m = seen[o_pt]
    new = np.cumsum(seen) - 1
    S = len(shots)
    start = [KannalaBrandt(lz.width, lz.height, lz.fx * (1 + noise.focal_start), lz.fy * (1 + noise.focal_start),
                           lz.width / 2, lz.height / 2) for lz in lenses]
    base = lc.Problem(cameras=PODS, labels=[f"campod-{p}" for p in PODS], start=start, shots=shots,
                      shot_cam=np.array(scam), rotvec=np.zeros((S, 3)), centre=np.zeros((S, 3)),
                      prior=np.full((S, 3), np.nan), prior_sd=np.full(S, np.nan),
                      points=pts[seen] + rng.normal(0, noise.point_start_m, (int(seen.sum()), 3)),
                      point_ids=np.flatnonzero(seen), obs_shot=o_shot[m], obs_point=new[o_pt[m]], obs_uv=o_uv[m])
    off = np.stack([Rotation.from_rotvec(np.radians(noise.rig_start_deg) * R_bc[k][:, 2] @ R_bc[k]).as_matrix()
                    for k in range(len(PODS))])
    dt = rng.normal(0, noise.rig_start_m, (len(PODS), 3))
    dt[:, 2] = 0.0  # rig_calibration holds the lever arms' vertical part to the start (lever_z_sd)
    q = rc.RigProblem(base, np.array(scap), list(range(len(cmd))), np.stack(Rwb_fc), np.stack(pwb_fc),
                      R_bc @ off, t_b + dt)
    return q, {"R_bc": R_bc, "t_b": t_b, "lenses": lenses, "fc_bias": fc_bias, "obs_theta": o_th[m],
               "obs_cam": np.array(scam)[o_shot[m]]}


def score(fit: rc.RigFit, truth: dict) -> dict:
    R, Rt = fit.R_bc, truth["R_bc"]
    absolute = [float(np.degrees(Rotation.from_matrix(R[k].T @ Rt[k]).magnitude())) for k in range(len(PODS))]
    # The rotation common to all pods, and what is left of each pod's error once it is removed.
    common = Rotation.from_matrix(np.stack([R[k] @ Rt[k].T for k in range(len(PODS))])).mean()
    relative = [float(np.degrees((common.inv() * Rotation.from_matrix(R[k] @ Rt[k].T)).magnitude())) for k in range(len(PODS))]
    # Mounts are relative to the body as the FC reports it, so a constant FC attitude error belongs in
    # them: against R_bc' = bias^T R_bc, what is left of the common part is the fit's own error.
    Rf = truth["fc_bias"].T @ Rt
    common_fc = Rotation.from_matrix(np.stack([R[k] @ Rf[k].T for k in range(len(PODS))])).mean()
    lens_px = {}
    for k, (fl, tl) in enumerate(zip(fit.lenses, truth["lenses"])):
        th = np.radians(ANGLES_DEG)
        lens_px[PODS[k]] = (fl.fx * fl.theta_d(th) - tl.fx * tl.theta_d(th)).tolist()
    bands = np.radians([0] + ANGLES_DEG + [90])
    obs = {PODS[k]: np.histogram(truth["obs_theta"][truth["obs_cam"] == k], bands)[0].tolist() for k in range(len(PODS))}
    return {"mount_abs_deg": dict(zip(PODS, absolute)), "mount_common_deg": float(np.degrees(common.magnitude())),
            "mount_common_vs_fc_frame_deg": float(np.degrees(common_fc.magnitude())),
            "mount_relative_deg": dict(zip(PODS, relative)),
            "lever_err_mm": {p: (1000 * (fit.t_b[k] - truth["t_b"][k])).tolist() for k, p in enumerate(PODS)},
            "fc_correction_median": np.median(fit.corrections, axis=0).tolist(),
            "lens_r_err_px": lens_px, "obs_by_angle": obs, "residual_px_median": float(np.median(fit.residual_px)),
            "iterations": fit.iterations, "seconds": fit.seconds, "status": fit.status}


def summarise(runs: list[dict]) -> dict:
    def stats(v):
        v = np.abs(np.array(v, float))
        return {"median": float(np.median(v)), "p90": float(np.percentile(v, 90)), "max": float(v.max())}
    out = {"mount_common_deg": stats([r["mount_common_deg"] for r in runs]),
           "mount_common_vs_fc_frame_deg": stats([r["mount_common_vs_fc_frame_deg"] for r in runs])}
    for p in PODS:
        out[p] = {"mount_abs_deg": stats([r["mount_abs_deg"][p] for r in runs]),
                  "mount_relative_deg": stats([r["mount_relative_deg"][p] for r in runs]),
                  "lever_err_mm": {ax: stats([r["lever_err_mm"][p][i] for r in runs]) for i, ax in enumerate("xyz")},
                  "lens_r_err_px": {str(a): stats([r["lens_r_err_px"][p][i] for r in runs]) for i, a in enumerate(ANGLES_DEG)}}
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("out", type=Path)
    ap.add_argument("--seeds", type=int, default=20)
    ap.add_argument("--height", type=float, default=3.0)
    ap.add_argument("--rotations", default="0,0", help="E,N of each stepped rotation, ';'-separated")
    ap.add_argument("--no-box", action="store_true")
    ap.add_argument("--box-heading", type=float, default=0.0)
    ap.add_argument("--stills-per-hold", type=int, default=4)
    ap.add_argument("--pixel-sd", type=float, default=0.5)
    ap.add_argument("--mode", default="individual", choices=["individual", "pooled"])
    a = ap.parse_args()
    pattern = Pattern(height_m=a.height, rotations=[tuple(map(float, r.split(","))) for r in a.rotations.split(";") if r],
                      box=not a.no_box, box_heading_deg=a.box_heading, stills_per_hold=a.stills_per_hold)
    noise, site = Noise(pixel_sd=a.pixel_sd), Site()
    runs = []
    for seed in range(a.seeds):
        t0 = time.time()
        q, truth = simulate(pattern, noise, site, seed)
        fit = rc.adjust(q, mode=a.mode)
        r = score(fit, truth)
        r.update({"seed": seed, "captures": len(q.captures), "observations": int(len(q.base.obs_shot)),
                  "points": int(len(q.base.points)), "wall_s": time.time() - t0})
        runs.append(r)
        print(f"seed {seed}: {r['captures']} captures, {r['observations']} obs, residual {r['residual_px_median']:.2f} px, "
              f"common {r['mount_common_deg']:.3f} deg (vs FC frame {r['mount_common_vs_fc_frame_deg']:.3f}), relative max {max(r['mount_relative_deg'].values()):.3f} deg, "
              f"lever max {max(abs(v) for p in PODS for v in r['lever_err_mm'][p][:2]):.1f} mm, {r['wall_s']:.0f} s", flush=True)
    sha = subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True, cwd=HERE).stdout.strip()
    a.out.write_text(json.dumps({"coordinator_git_sha": sha, "pattern": pattern.__dict__, "noise": noise.__dict__,
                                 "site": site.__dict__, "mode": a.mode, "summary": summarise(runs), "runs": runs}, indent=1))


if __name__ == "__main__":
    main()
