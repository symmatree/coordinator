"""Rig calibration: the pods' mounts on the FC body, fitted in one bundle adjustment with the FC's
pose at each capture as a prior.

Where `lens_calibration.adjust` leaves every still's pose free, this ties the stills of one capture
together through the rig:

- **Per pod (fitted, shared by every capture):** the camera-to-body rotation `R_bc` and the lever
  arm `t_b`, in the sim's body frame (FLU, `mapping/sim/rig.py`). `R_bc` is the starting rig's times
  a small rotation, so it never meets a rotation vector's singularity at 180 deg.
- **Per capture (fitted):** a small correction to the FC's pose -- a rotation `dtheta` applied in the
  body frame and a translation `dp` in the world frame -- held to zero by priors with a standard
  deviation per axis (roll, pitch, yaw; east, north, up). The FC's own pose is taken at each still's
  FC time, so pods that expose a few ms apart each get the FC pose of their own instant.
- **Lens and points** as in `lens_calibration`: fx, fy, cx, cy per camera, k pooled or per camera,
  points eliminated by Schur complement.

A camera's pose is `R_wc = R_wb exp(dtheta) R_bc` and centre `p_wb + dp + R_wb exp(dtheta) t_b`.
The gauge is fixed by the priors on the corrections, so a rotation common to every pod and an
offset common to every capture's correction trade against each other only through those priors.

**What a rotation about yaw cannot fix.** Turning about the vertical never moves a camera up or
down relative to the FC origin, so the lever arms' vertical part is the same thing, in the data, as
a bias in the FC's height. `lever_z_sd` holds it to the starting rig.

The FC's pose comes from `fc_poses`: attitude from `XKF1` (core 0), position from `POS`, with the
height optionally replaced by RTK-fixed GPS or the rangefinder (the rules for each are
`docs/flight-data-interpretation.md`, "Altitude"), put into the run's topocentric frame.
"""

from __future__ import annotations

import json
import sys
import time
from dataclasses import dataclass, field, replace
from pathlib import Path

import numpy as np
import scipy.sparse as sp
from scipy.spatial.transform import Rotation, Slerp

from mapping import lens_calibration as lc
from mapping.lens import KannalaBrandt
from mapping.sim.rig import attitude_flu_enu, mount_rotation


def mount_angles(R_bc: np.ndarray) -> tuple[float, float, float]:
    """The inverse of `sim.rig.mount_rotation`: (azimuth, depression, roll) in degrees."""
    z = R_bc[:, 2]
    az = float(np.degrees(np.arctan2(-z[1], z[0])) % 360)
    dep = float(np.degrees(np.arcsin(np.clip(-z[2], -1, 1))))
    Rr = mount_rotation(az, dep, 0.0).T @ R_bc
    return az, dep, float(np.degrees(np.arctan2(Rr[1, 0], Rr[0, 0])))


# --- the FC's pose at each still ----------------------------------------------------------------


def _lla_to_enu(lat: np.ndarray, lon: np.ndarray, alt: np.ndarray, ref: dict) -> np.ndarray:
    """WGS84 to the topocentric frame at `ref` (OpenSfM's `reference_lla.json`), through ECEF."""
    a, e2 = 6378137.0, 6.69437999014e-3

    def ecef(la, lo, h):
        la, lo = np.radians(la), np.radians(lo)
        n = a / np.sqrt(1 - e2 * np.sin(la) ** 2)
        return np.stack([(n + h) * np.cos(la) * np.cos(lo), (n + h) * np.cos(la) * np.sin(lo), (n * (1 - e2) + h) * np.sin(la)], -1)

    la0, lo0 = np.radians(ref["latitude"]), np.radians(ref["longitude"])
    d = ecef(lat, lon, alt) - ecef(np.array(ref["latitude"]), np.array(ref["longitude"]), np.array(ref["altitude"]))
    R = np.array([[-np.sin(lo0), np.cos(lo0), 0],
                  [-np.sin(la0) * np.cos(lo0), -np.sin(la0) * np.sin(lo0), np.cos(la0)],
                  [np.cos(la0) * np.cos(lo0), np.cos(la0) * np.sin(lo0), np.sin(la0)]])
    return d @ R.T


HEIGHTS = ("ekf", "gps", "rangefinder")


def fc_poses(fc_bin: Path, t: np.ndarray, ref: dict, height: str = "ekf") -> tuple[np.ndarray, np.ndarray, dict]:
    """The FC's body-to-world rotation (S, 3, 3; FLU to ENU) and origin (S, 3; the run's
    topocentric frame) at FC times t (s), and what was used.

    `height`: `ekf` keeps `POS.Alt`; `gps` uses `GPS.Alt` (receiver 0, RTK fixed only) and
    `rangefinder` the tilt-corrected rangefinder (`Stat` 4 only, less `RNGFND1_GNDCLR`, plus its
    offset below the origin), each moved by one constant -- its median difference from `POS.Alt`
    over t -- since each has its own datum. Every t must have the chosen source within its usual
    sample gap: a still without one is an error, not a fallback."""
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "analysis"))
    from ardupilot_log import parse_log

    assert height in HEIGHTS, height
    F, _, _ = parse_log(fc_bin, ["XKF1", "POS", "GPS", "RFND", "ATT", "PARM"])
    ts = lambda df: df.TimeUS.to_numpy(float) / 1e6

    def interp(tt, v, max_gap, name):
        i = np.clip(np.searchsorted(tt, t), 1, len(tt) - 1)
        ok = (t >= tt[0]) & (t <= tt[-1]) & (tt[i] - tt[i - 1] <= max_gap)
        assert ok.all(), f"{name}: {(~ok).sum()} of {len(t)} stills have no sample within {max_gap} s"
        return np.interp(t, tt, v)

    xk = F["XKF1"]
    xk = xk[xk.C == 0].sort_values("TimeUS")
    att = Slerp(ts(xk), Rotation.from_matrix(np.stack([attitude_flu_enu(r, p, y) for r, p, y in zip(xk.Roll, xk.Pitch, xk.Yaw)])))
    R_wb = att(t).as_matrix()

    pos = F["POS"].sort_values("TimeUS")
    lat, lon, alt = (interp(ts(pos), pos[k].to_numpy(float), 0.2, "POS") for k in ("Lat", "Lng", "Alt"))
    used = {"attitude": "XKF1 core 0", "position": "POS", "height": "POS.Alt"}
    if height != "ekf":
        P = F["PARM"].drop_duplicates("Name", keep="last").set_index("Name").Value
        if height == "gps":
            g = F["GPS"]
            g = g[(g.I == 0) & (g.Status == 6)].sort_values("TimeUS")
            h = interp(ts(g), g.Alt.to_numpy(float), 0.5, "GPS (RTK fixed)")
        else:
            rf = F["RFND"]
            rf = rf[rf.Stat == 4].sort_values("TimeUS")
            a = F["ATT"].sort_values("TimeUS")
            tr = ts(rf)
            roll, pitch = (np.radians(np.interp(tr, ts(a), a[k].to_numpy(float))) for k in ("Roll", "Pitch"))
            px, py, pz = (float(P[f"RNGFND1_POS_{c}"]) for c in "XYZ")
            below = -np.sin(pitch) * px + np.cos(pitch) * np.sin(roll) * py + np.cos(pitch) * np.cos(roll) * pz
            hr = rf.Dist.to_numpy(float) * np.cos(roll) * np.cos(pitch) - float(P["RNGFND1_GNDCLR"]) + below
            h = interp(tr, hr, 0.2, "RFND (Stat 4)")
        offset = float(np.median(alt - h))
        alt = h + offset
        used.update({"height": height, "height_offset_m": offset})
    return R_wb, _lla_to_enu(lat, lon, alt, ref), used


# --- the problem --------------------------------------------------------------------------------


@dataclass
class RigProblem:
    """A `lens_calibration.Problem` (its shots' cameras are the pods) plus what ties its shots."""

    base: lc.Problem
    shot_cap: np.ndarray  # (S,) capture index
    captures: list  # a label per capture (the frame number)
    R_wb: np.ndarray  # (S, 3, 3) FC body (FLU) to world, at each shot's own time
    p_wb: np.ndarray  # (S, 3) FC origin in the run's topocentric frame
    R_bc0: np.ndarray  # (K, 3, 3) starting camera-to-body rotation per camera
    t_b0: np.ndarray  # (K, 3) starting lever arm, FLU metres
    used: dict = field(default_factory=dict)


@dataclass
class RigLayout(lc.Layout):
    """lens | rig (6 per camera) | captures (6 each) | points. `shot0` is where the rig block
    starts, so `lc.Layout`'s lens indexing holds; `point0`, `size` and `n_point` are what the
    Schur step reads."""

    n_cap: int = 0

    @property
    def rig0(self) -> int:
        return self.k0 + self.n_kpar

    @property
    def cap0(self) -> int:
        return self.rig0 + 6 * self.n_cam

    @property
    def point0(self) -> int:
        return self.cap0 + 6 * self.n_cap


@dataclass
class Sigmas:
    """Prior standard deviations on each capture's correction to the FC pose, and on the lever arms'
    vertical part (see the module docstring)."""

    roll_deg: float = 0.5
    pitch_deg: float = 0.5
    yaw_deg: float = 2.0
    horizontal_m: float = 0.05
    vertical_m: float = 0.05
    lever_z_m: float = 0.001


def _poses(x: np.ndarray, q: RigProblem, L: RigLayout) -> tuple[np.ndarray, np.ndarray]:
    """Per shot: world-to-camera rotation (S, 3, 3) and camera centre (S, 3)."""
    p = q.base
    rig = x[L.rig0:L.cap0].reshape(-1, 6)
    cap = x[L.cap0:L.point0].reshape(-1, 6)
    R_bc = q.R_bc0 @ Rotation.from_rotvec(rig[:, :3]).as_matrix()
    Rwb = q.R_wb @ Rotation.from_rotvec(cap[:, :3]).as_matrix()[q.shot_cap]
    R_wc = Rwb @ R_bc[p.shot_cam]
    centre = q.p_wb + cap[q.shot_cap, 3:] + np.einsum("sij,sj->si", Rwb, rig[p.shot_cam, 3:])
    return np.transpose(R_wc, (0, 2, 1)), centre


def _residuals(x: np.ndarray, q: RigProblem, L: RigLayout, sig: Sigmas) -> np.ndarray:
    p = q.base
    R_cw, centre = _poses(x, q, L)
    X = x[L.point0:].reshape(-1, 3)
    res = lc.pixel_residuals(x, L, p.shot_cam[p.obs_shot], R_cw[p.obs_shot], centre[p.obs_shot], X[p.obs_point], p.obs_uv)
    cap = x[L.cap0:L.point0].reshape(-1, 6)
    sd = np.array([np.radians(sig.roll_deg), np.radians(sig.pitch_deg), np.radians(sig.yaw_deg),
                   sig.horizontal_m, sig.horizontal_m, sig.vertical_m])
    rig = x[L.rig0:L.cap0].reshape(-1, 6)
    lever_z = (rig[:, 5] - q.t_b0[:, 2]) / sig.lever_z_m
    return np.concatenate([res.ravel(), (cap / sd).ravel(), lever_z])


def _jacobian(x: np.ndarray, q: RigProblem, L: RigLayout, sig: Sigmas) -> sp.csr_matrix:
    """`_residuals`' Jacobian, analytically. With E = exp: the pod's mount R_bc = R_bc0 E(w), the
    capture's body R_wb E(dth), the camera R_cw = (R_wb E(dth) R_bc)^T, centre
    p_wb + dp + R_wb E(dth) t, and the ray R_cw (X - centre)."""
    p = q.base
    n = len(p.obs_shot)
    rig = x[L.rig0:L.cap0].reshape(-1, 6)
    cap = x[L.cap0:L.point0].reshape(-1, 6)
    X = x[L.point0:].reshape(-1, 3)
    Ew = Rotation.from_rotvec(rig[:, :3]).as_matrix()
    Ed = Rotation.from_rotvec(cap[:, :3]).as_matrix()
    R_bc = q.R_bc0 @ Ew
    Rwb = q.R_wb @ Ed[q.shot_cap]                               # per shot
    R_cw = np.transpose(Rwb @ R_bc[p.shot_cam], (0, 2, 1))
    t = rig[p.shot_cam, 3:]
    centre = q.p_wb + cap[q.shot_cap, 3:] + np.einsum("sij,sj->si", Rwb, t)
    o_s, o_cam, o_cap = p.obs_shot, p.shot_cam[p.obs_shot], q.shot_cap[p.obs_shot]
    d = X[p.obs_point] - centre[o_s]
    ray = np.einsum("nij,nj->ni", R_cw[o_s], d)
    _, J_ray, J_lens, J_k = lc.projection_derivatives(x, L, o_cam, ray)
    Rc = R_cw[o_s]
    # mount rotation: ray = E(-w) (R_bc0^T Rwb^T d)
    d_w = J_ray @ (lc.skew(ray) @ lc.left_jacobian(-rig[o_cam, :3]))
    # capture rotation: through the camera's rotation, and through the lever arm's centre
    qv = np.einsum("nji,nj->ni", Ed[o_cap], np.einsum("nji,nj->ni", q.R_wb[o_s], d))   # E(-dth) R_wb^T d
    rot = np.einsum("nji,njk->nik", R_bc[o_cam], lc.skew(qv) @ lc.left_jacobian(-cap[o_cap, :3]))
    Et = np.einsum("nij,nj->ni", Ed[o_cap], t[o_s])
    dc = q.R_wb[o_s] @ (-lc.skew(Et) @ lc.left_jacobian(cap[o_cap, :3]))
    d_th = J_ray @ (rot - Rc @ dc)
    d_dp = J_ray @ -Rc
    d_t = J_ray @ (-Rc @ Rwb[o_s])
    d_X = J_ray @ Rc
    r, c, v = lc.observation_jacobian(2 * np.arange(n), L, o_cam, J_lens, J_k, [
        (L.rig0 + 6 * o_cam, d_w), (L.rig0 + 6 * o_cam + 3, d_t),
        (L.cap0 + 6 * o_cap, d_th), (L.cap0 + 6 * o_cap + 3, d_dp), (L.point0 + 3 * p.obs_point, d_X)])
    sd = np.array([np.radians(sig.roll_deg), np.radians(sig.pitch_deg), np.radians(sig.yaw_deg),
                   sig.horizontal_m, sig.horizontal_m, sig.vertical_m])
    pr_r = [2 * n + np.arange(6 * L.n_cap), 2 * n + 6 * L.n_cap + np.arange(L.n_cam)]
    pr_c = [L.cap0 + np.arange(6 * L.n_cap), L.rig0 + 6 * np.arange(L.n_cam) + 5]
    pr_v = [np.tile(1 / sd, L.n_cap), np.full(L.n_cam, 1 / sig.lever_z_m)]
    m = 2 * n + 6 * L.n_cap + L.n_cam
    return sp.csr_matrix((np.concatenate([v] + pr_v), (np.concatenate([r] + pr_r), np.concatenate([c] + pr_c))), shape=(m, L.size))


def _sparsity(q: RigProblem, L: RigLayout) -> sp.csr_matrix:
    p = q.base
    n = len(p.obs_shot)
    cam = p.shot_cam[p.obs_shot]
    cap = q.shot_cap[p.obs_shot]
    cols = [4 * cam + j for j in range(4)]
    cols += [L.k_index(cam, j) for j in range(L.n_k)]
    cols += [L.rig0 + 6 * cam + j for j in range(6)]
    cols += [L.cap0 + 6 * cap + j for j in range(6)]
    cols += [L.point0 + 3 * p.obs_point + j for j in range(3)]
    C = np.stack(cols, 1)
    rows = np.repeat(np.arange(n), C.shape[1])
    r = [2 * rows, 2 * rows + 1, 2 * n + np.arange(6 * L.n_cap), 2 * n + 6 * L.n_cap + np.arange(L.n_cam)]
    c = [C.ravel(), C.ravel(), L.cap0 + np.arange(6 * L.n_cap), L.rig0 + 6 * np.arange(L.n_cam) + 5]
    r, c = np.concatenate(r), np.concatenate(c)
    return sp.csr_matrix((np.ones(len(r), dtype=np.int8), (r, c)), shape=(2 * n + 6 * L.n_cap + L.n_cam, L.size))


@dataclass
class RigFit:
    problem: RigProblem  # what was fitted: the input less the observations rejected in the fit
    sigmas: Sigmas
    layout: RigLayout
    x: np.ndarray
    lenses: list[KannalaBrandt]
    R_bc: np.ndarray  # (K, 3, 3)
    t_b: np.ndarray  # (K, 3)
    corrections: np.ndarray  # (C, 6): roll, pitch, yaw (deg, body axes x, y, z), east, north, up (m)
    residual_px: np.ndarray  # (N,)
    status: int
    message: str
    iterations: int
    seconds: float

    def mounts(self) -> list[dict]:
        out = []
        for k, lab in enumerate(self.problem.base.labels):
            az, dep, roll = mount_angles(self.R_bc[k])
            out.append({"camera": lab, "azimuth_deg": az, "depression_deg": dep, "roll_deg": roll,
                        "position_m": self.t_b[k].tolist()})
        return out


def _adjust_once(q: RigProblem, mode: str, n_k: int, lenses: list[KannalaBrandt], sig: Sigmas,
                 max_iter: int, x_prev: np.ndarray | None) -> RigFit:
    p = q.base
    L = RigLayout(len(p.cameras), n_k, mode == "pooled", len(p.shots), len(p.points), n_cap=len(q.captures))
    if x_prev is None:
        x0 = np.zeros(L.size)
        for c, lz in enumerate(lenses):
            x0[4 * c:4 * c + 4] = lz.fx, lz.fy, lz.cx, lz.cy
            if not L.pooled:
                x0[L.k0 + c * n_k:L.k0 + (c + 1) * n_k] = lz.k[:n_k]
        if L.pooled:
            x0[L.k0:L.k0 + n_k] = np.mean([lz.k[:n_k] for lz in lenses], axis=0)
        x0[L.rig0:L.cap0] = np.hstack([np.zeros((L.n_cam, 3)), q.t_b0]).ravel()
        x0[L.point0:] = p.points.ravel()
    else:
        x0 = x_prev
    t0 = time.time()
    x, J, status, message, iters = lc._levenberg_marquardt(lambda v: _residuals(v, q, L, sig), x0, _sparsity(q, L), L, max_iter,
                                                           jac_fn=lambda v: _jacobian(v, q, L, sig))
    n = len(p.obs_shot)
    res = _residuals(x, q, L, sig)[:2 * n].reshape(-1, 2)
    rig = x[L.rig0:L.cap0].reshape(-1, 6)
    cap = x[L.cap0:L.point0].reshape(-1, 6)
    corr = np.hstack([np.degrees(cap[:, :3]), cap[:, 3:]])
    return RigFit(q, sig, L, x, lc.unpack_lenses(p, L, x), q.R_bc0 @ Rotation.from_rotvec(rig[:, :3]).as_matrix(),
                  rig[:, 3:].copy(), corr, np.linalg.norm(res, axis=1), status, message, iters, time.time() - t0)


def adjust(q: RigProblem, mode: str = "pooled", n_k: int = 4, sig: Sigmas = Sigmas(), reject_sigma: float = 5.0,
           max_iter: int = 300) -> RigFit:
    """Rig bundle adjustment, starting from the problem's lenses and rig. As `lens_calibration.adjust`:
    plain least squares, then observations past `reject_sigma` robust sigmas left out and the fit
    repeated from where it stopped. `q` is not changed."""
    first = _adjust_once(q, mode, n_k, q.base.start, sig, max_iter, None)
    sigma = float(np.median(first.residual_px)) / 1.1774
    bad = first.residual_px > reject_sigma * sigma
    L = first.layout
    b = q.base
    nb = replace(b, points=first.x[L.point0:].reshape(-1, 3).copy(), obs_shot=b.obs_shot[~bad],
                 obs_point=b.obs_point[~bad], obs_uv=b.obs_uv[~bad],
                 dropped={**b.dropped, "observations_rejected_in_fit": int(bad.sum()), "reject_threshold_px": reject_sigma * sigma})
    q2 = replace(q, base=nb)
    if not bad.any():
        return replace(first, problem=q2)
    return _adjust_once(q2, mode, n_k, first.lenses, sig, max_iter, first.x)


def problem(base: lc.Problem, capture_of: dict[str, object], fc_bin: Path, fc_s: dict[str, float], ref: dict,
            rig: dict, height: str = "ekf") -> RigProblem:
    """A rig problem from a lens problem. `capture_of` and `fc_s` map each shot name to its capture
    label and FC time; `rig` is a sim rig config's `rig` block, whose cameras are matched to the
    problem's camera labels by name (`campod-ne` takes the camera named `ne`)."""
    caps = sorted({capture_of[s] for s in base.shots})
    ci = {c: i for i, c in enumerate(caps)}
    by_name = {c["name"]: c for c in rig["cameras"]}
    mounts = [by_name[lab.split("-")[-1]] for lab in base.labels]
    R_bc0 = np.stack([mount_rotation(m["azimuth_deg"], m["depression_deg"], m.get("roll_deg", 0.0)) for m in mounts])
    t_b0 = np.array([m.get("position_m", (0.0, 0.0, 0.0)) for m in mounts], dtype=float)
    R_wb, p_wb, used = fc_poses(fc_bin, np.array([fc_s[s] for s in base.shots]), ref, height)
    return RigProblem(base, np.array([ci[capture_of[s]] for s in base.shots]), caps, R_wb, p_wb, R_bc0, t_b0, used)


def load_run(run_dir: Path, flight_dir: Path, include_shots: str, rig_config: Path, height: str = "ekf",
             **load_kw) -> RigProblem:
    """A rig problem from an ODM flight run with `flight_priors.py` priors: shots by
    `lens_calibration.load` (`include_shots` and `load_kw` passed on), captures by frame number."""
    import yaml

    base = lc.load(run_dir / "opensfm", include_shots=include_shots, **load_kw)
    pri = json.loads((run_dir / "priors.json").read_text())
    fc_s = {s["image"]: s["fc_s"] for s in pri["stills"]}
    ref = json.loads((run_dir / "opensfm" / "reference_lla.json").read_text())
    return problem(base, {s: int(s.split("_")[1]) for s in base.shots}, flight_dir / pri["fc_log"]["name"], fc_s, ref,
                   yaml.safe_load(rig_config.read_text())["rig"], height)
