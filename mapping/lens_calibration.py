"""Lens calibration from a reconstruction: refit poses, points and Kannala-Brandt intrinsics.

Starts from an OpenSfM reconstruction (ODM's `opensfm/`) and its `tracks.csv`, keeps each
observation the reconstruction accepted (within `gate_px` of where it projects), and runs one bundle
adjustment in which every camera's focal length and principal point, and the distortion k1..k4, are
free alongside every shot pose and every point. Distortion is either per camera (`individual`) or one
set shared by all of them (`pooled`, a module-level curve). Shot centres are held to their GPS
priors at the reconstruction's `gps_dop`.

What OpenSfM's own adjustment does differently, and why this is a separate fit: it starts every
camera from equidistant, holds k4 at 0 and reports no uncertainty, so how much of a fitted shape came
from the data cannot be told from its output.

The lens model is `lens.KannalaBrandt` (OpenSfM's `fisheye_opencv`) with fx and fy fitted
separately; whether they differ is left to the data. r(theta) is reported along x, in fx pixels.
Pixel coordinates follow `lens.py`: (0, 0) is the top-left corner of the top-left pixel.

**Uncertainty.** `marginal_information` reduces the Gauss-Newton information J^T J to the intrinsic
parameters (points, then shot poses, eliminated by Schur complement), scaled by the residuals' robust
variance. Its eigenvalues say which combinations of focal length, centre and distortion the data
determined. A combination whose eigenvalue is near zero is reported as undetermined rather than
inverted into a confident error bar: an inverse of a near-singular matrix is what produced NaN and
+/-1 px figures on fits whose focal length then moved 25-60 px between runs. These are the fit's own
statistical bounds under its model; they do not include model error, and agreement between
independent fits (`camera-calibration.ipynb`) is the stronger check.

**The shape family.** `family_fit` places a fitted r(theta) on one axis: r = f tan(a theta) / a for
a > 0 (1 rectilinear, 0.5 stereographic), f theta at a = 0 (equidistant), f sin(|a| theta) / |a|
for a < 0 (-0.5 equisolid, -1 orthographic), over the angles the observations reach.
"""

from __future__ import annotations

import json
import re
import time
from dataclasses import dataclass, field, replace
from pathlib import Path

import numpy as np
import scipy.sparse as sp
from scipy.spatial.transform import Rotation

from mapping import opensfm_data as od
from mapping.lens import KannalaBrandt

NAMED_SHAPES = {"rectilinear": 1.0, "stereographic": 0.5, "equidistant": 0.0, "equisolid": -0.5, "orthographic": -1.0}


def shape_radius(a: float, theta: np.ndarray) -> np.ndarray:
    """Radius per unit focal length of the one-parameter projection family (module docstring)."""
    if abs(a) < 1e-9:
        return np.asarray(theta, dtype=np.float64)
    if a > 0:
        return np.tan(a * theta) / a
    return np.sin(-a * theta) / -a


# --- the problem -------------------------------------------------------------------------------


@dataclass
class Problem:
    """What a fit starts from. Arrays are aligned by index; `cameras` and `shots` name them."""

    cameras: list[str]  # OpenSfM camera ids
    labels: list[str]  # a short name per camera, from its shots' file names (e.g. campod-ne)
    start: list[KannalaBrandt]  # per camera, the reconstruction's own intrinsics
    shots: list[str]
    shot_cam: np.ndarray  # (S,) camera index
    rotvec: np.ndarray  # (S, 3) world -> camera, OpenSfM's `rotation`
    centre: np.ndarray  # (S, 3) topocentric metres
    prior: np.ndarray  # (S, 3) GPS position, topocentric, NaN where none
    prior_sd: np.ndarray  # (S,) metres
    points: np.ndarray  # (P, 3)
    point_ids: np.ndarray  # (P,) OpenSfM track id
    obs_shot: np.ndarray  # (N,)
    obs_point: np.ndarray  # (N,)
    obs_uv: np.ndarray  # (N, 2) pixels
    dropped: dict = field(default_factory=dict)  # what `load` left out, counted


def camera_lens(c: dict) -> KannalaBrandt:
    assert c["projection_type"] == "fisheye_opencv", c["projection_type"]
    w, h = int(c["width"]), int(c["height"])
    size = max(w, h)
    # reconstruction.json carries focal_x / focal_y; camera_models.json and our own output, focal and
    # aspect_ratio.
    fx = c["focal_x"] * size if "focal_x" in c else c["focal"] * size
    fy = c["focal_y"] * size if "focal_y" in c else fx * c.get("aspect_ratio", 1.0)
    return KannalaBrandt(
        w, h, fx, fy, w / 2 + c.get("c_x", 0.0) * size, h / 2 + c.get("c_y", 0.0) * size,
        (c.get("k1", 0.0), c.get("k2", 0.0), c.get("k3", 0.0), c.get("k4", 0.0)),
    )


def load(opensfm: Path, exclude_shots: str = "", gate_px: float = 20.0, cameras: str = "", include_shots: str = "",
         max_points: int = 0, keep_beyond_deg: float = 45.0, seed: int = 0) -> Problem:
    """The largest reconstruction in `reconstruction.topocentric.json` and its observations.

    - `include_shots`: a regex; only matching shots are kept (e.g. one part of a flight); "" keeps all.
    - `exclude_shots`: a regex; matching shots are left out (e.g. stills on the ground).
    - `cameras`: a regex on the camera labels to keep; "" keeps every camera present.
    - `gate_px`: an observation further than this from where the reconstruction projects its point
      is one OpenSfM rejected (`tracks.csv` keeps those) and is left out.
    - `max_points`: if set, keep every point with an observation beyond `keep_beyond_deg` off axis
      and a random sample of the rest, up to this many in all -- the edges are what a lens fit is
      short of, so they are never the ones sampled away.
    """
    recs = json.loads((opensfm / "reconstruction.topocentric.json").read_text())
    rec = max(recs, key=lambda r: len(r["shots"]))
    names, T = od.read_tracks(opensfm / "tracks.csv")

    cam_ids = sorted(rec["cameras"])
    lenses = {c: camera_lens(rec["cameras"][c]) for c in cam_ids}
    label_of = {}
    for c in cam_ids:
        pre = [n.split("_")[0] for n, s in rec["shots"].items() if s["camera"] == c]
        label_of[c] = max(set(pre), key=pre.count) if pre else c
    keep_cam = [c for c in cam_ids if not cameras or re.search(cameras, label_of[c])]
    shots = sorted(n for n, s in rec["shots"].items()
                   if s["camera"] in keep_cam and not (include_shots and not re.search(include_shots, n))
                   and not (exclude_shots and re.search(exclude_shots, n)))
    dropped = {"shots_in_reconstruction": len(rec["shots"]), "shots_kept": len(shots)}

    cam_index = {c: i for i, c in enumerate(keep_cam)}
    shot_index = {n: i for i, n in enumerate(shots)}
    S = len(shots)
    shot_cam = np.array([cam_index[rec["shots"][n]["camera"]] for n in shots], dtype=np.int32)
    rotvec = np.array([rec["shots"][n]["rotation"] for n in shots], dtype=np.float64)
    trans = np.array([rec["shots"][n]["translation"] for n in shots], dtype=np.float64)
    R = Rotation.from_rotvec(rotvec).as_matrix()
    centre = -np.einsum("sji,sj->si", R, trans)
    prior = np.full((S, 3), np.nan)
    prior_sd = np.full(S, np.nan)
    for i, n in enumerate(shots):
        s = rec["shots"][n]
        if "gps_position" in s:
            prior[i] = s["gps_position"]
            prior_sd[i] = s.get("gps_dop", np.nan)

    point_ids = np.array(sorted(int(k) for k in rec["points"]), dtype=np.int64)
    points = np.array([rec["points"][str(k)]["coordinates"] for k in point_ids], dtype=np.float64)

    # Observations of kept shots on reconstructed points.
    img_shot = np.array([shot_index.get(n, -1) for n in names], dtype=np.int64)
    o_shot = img_shot[T["image"]]
    row = np.searchsorted(point_ids, T["track"])
    row_ok = (row < len(point_ids)) & (point_ids[np.minimum(row, len(point_ids) - 1)] == T["track"])
    keep = (o_shot >= 0) & row_ok
    o_shot, o_point = o_shot[keep], row[keep]
    o_uv = np.empty((keep.sum(), 2))
    for c in range(len(keep_cam)):
        m = shot_cam[o_shot] == c
        lz = lenses[keep_cam[c]]
        o_uv[m] = od.to_pixels(np.stack([T["x"][keep][m], T["y"][keep][m]], 1), lz.width, lz.height)
    dropped["observations_of_kept_shots"] = int(keep.sum())

    start = [lenses[c] for c in keep_cam]
    proj, theta = _project(start, shot_cam[o_shot], R[o_shot], centre[o_shot], points[o_point])
    err = np.linalg.norm(proj - o_uv, axis=1)
    g = np.isfinite(err) & (err < gate_px)
    dropped["observations_over_gate"] = int((~g).sum())
    o_shot, o_point, o_uv, theta = o_shot[g], o_point[g], o_uv[g], theta[g]

    # Points need two views to say anything about the lens.
    n_obs = np.bincount(o_point, minlength=len(points))
    use = n_obs >= 2
    if max_points and use.sum() > max_points:
        far = np.zeros(len(points), dtype=bool)
        far[o_point[theta > np.radians(keep_beyond_deg)]] = True
        far &= use
        cand = np.flatnonzero(use & ~far)
        budget = max(0, max_points - int(far.sum()))
        take = np.random.default_rng(seed).choice(cand, size=min(budget, len(cand)), replace=False)
        use = far.copy()
        use[take] = True
        dropped["points_sampled_away"] = int((n_obs >= 2).sum() - use.sum())
    dropped["points_single_view"] = int((n_obs == 1).sum())
    m = use[o_point]
    new = np.cumsum(use) - 1
    o_shot, o_point, o_uv = o_shot[m], new[o_point[m]], o_uv[m]

    # Shots left with no observations carry no information; drop them too.
    has = np.bincount(o_shot, minlength=S) > 0
    dropped["shots_without_observations"] = int((~has).sum())
    snew = np.cumsum(has) - 1
    return Problem(
        cameras=keep_cam, labels=[label_of[c] for c in keep_cam], start=start,
        shots=[n for n, h in zip(shots, has) if h], shot_cam=shot_cam[has], rotvec=rotvec[has],
        centre=centre[has], prior=prior[has], prior_sd=prior_sd[has],
        points=points[use], point_ids=point_ids[use],
        obs_shot=snew[o_shot], obs_point=o_point, obs_uv=o_uv, dropped=dropped,
    )


def _project(lenses: list[KannalaBrandt], cam: np.ndarray, R_cw: np.ndarray, centre: np.ndarray,
             X: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Per observation: pixels and off-axis angle. R_cw is world -> camera."""
    ray = np.einsum("nij,nj->ni", R_cw, X - centre)
    uv = np.full((len(X), 2), np.nan)
    th = np.arctan2(np.hypot(ray[:, 0], ray[:, 1]), ray[:, 2])
    for c, lz in enumerate(lenses):
        m = cam == c
        uv[m] = lz.project(ray[m])
    uv[ray[:, 2] <= 0] = np.nan
    return uv, th


# --- the adjustment ----------------------------------------------------------------------------


@dataclass
class Layout:
    """Where each block sits in the parameter vector."""

    n_cam: int
    n_k: int
    pooled: bool
    n_shot: int
    n_point: int

    @property
    def k0(self) -> int:  # fx, fy, cx, cy per camera come first
        return 4 * self.n_cam

    @property
    def n_kpar(self) -> int:
        return self.n_k * (1 if self.pooled else self.n_cam)

    @property
    def shot0(self) -> int:
        return self.k0 + self.n_kpar

    @property
    def point0(self) -> int:
        return self.shot0 + 6 * self.n_shot

    @property
    def n_lens(self) -> int:
        return self.shot0

    @property
    def size(self) -> int:
        return self.point0 + 3 * self.n_point

    def k_index(self, cam: np.ndarray, j: int) -> np.ndarray:
        return self.k0 + j + (0 if self.pooled else 1) * cam * self.n_k


def _pack(p: Problem, L: Layout, lenses: list[KannalaBrandt]) -> np.ndarray:
    x = np.zeros(L.size)
    for c, lz in enumerate(lenses):
        x[4 * c:4 * c + 4] = lz.fx, lz.fy, lz.cx, lz.cy
        if not L.pooled:
            x[L.k0 + c * L.n_k:L.k0 + (c + 1) * L.n_k] = lz.k[:L.n_k]
    if L.pooled:
        x[L.k0:L.k0 + L.n_k] = np.mean([lz.k[:L.n_k] for lz in lenses], axis=0)
    x[L.shot0:L.point0] = np.hstack([p.rotvec, p.centre]).ravel()
    x[L.point0:] = p.points.ravel()
    return x


def unpack_lenses(p: Problem, L: Layout, x: np.ndarray) -> list[KannalaBrandt]:
    out = []
    for c, lz in enumerate(p.start):
        fx, fy, cx, cy = x[4 * c:4 * c + 4]
        ks = x[L.k0:L.k0 + L.n_k] if L.pooled else x[L.k0 + c * L.n_k:L.k0 + (c + 1) * L.n_k]
        k = tuple(ks) + (0.0,) * (4 - L.n_k)
        out.append(KannalaBrandt(lz.width, lz.height, fx, fy, cx, cy, k))
    return out


def pixel_residuals(x: np.ndarray, L: Layout, cam: np.ndarray, R_cw: np.ndarray, centre: np.ndarray,
                    X: np.ndarray, uv: np.ndarray) -> np.ndarray:
    """Per observation (N, 2): projected minus observed pixels, with the intrinsics read from x's
    lens block (fx, fy, cx, cy per camera, then k) for each observation's camera index `cam`."""
    fx = x[4 * cam]
    fy = x[4 * cam + 1]
    cx = x[4 * cam + 2]
    cy = x[4 * cam + 3]
    k = np.stack([x[L.k_index(cam, j)] for j in range(L.n_k)], 1)
    ray = np.einsum("nij,nj->ni", R_cw, X - centre)
    r = np.hypot(ray[:, 0], ray[:, 1])
    th = np.arctan2(r, ray[:, 2])
    t2 = th * th
    poly = np.zeros_like(th)
    for j in range(L.n_k - 1, -1, -1):
        poly = (poly + k[:, j]) * t2
    td = th * (1 + poly)
    s = np.where(r > 1e-12, td / np.maximum(r, 1e-12), 0.0)
    res = np.empty((len(th), 2))
    res[:, 0] = fx * ray[:, 0] * s + cx - uv[:, 0]
    res[:, 1] = fy * ray[:, 1] * s + cy - uv[:, 1]
    return res


def skew(v: np.ndarray) -> np.ndarray:
    """(N, 3) -> (N, 3, 3): [v]x, so that skew(v) @ u = v x u."""
    S = np.zeros(v.shape[:-1] + (3, 3))
    S[..., 0, 1], S[..., 0, 2], S[..., 1, 2] = -v[..., 2], v[..., 1], -v[..., 0]
    S[..., 1, 0], S[..., 2, 0], S[..., 2, 1] = v[..., 2], -v[..., 1], v[..., 0]
    return S


def left_jacobian(w: np.ndarray) -> np.ndarray:
    """(N, 3) rotation vectors -> (N, 3, 3) SO(3) left Jacobians: exp(w + dw) = exp(J dw) exp(w) to
    first order, so d(exp(w) v)/dw = -[exp(w) v]x J."""
    th = np.linalg.norm(w, axis=-1)[..., None, None]
    W = skew(w)
    small = th < 1e-6
    t = np.where(small, 1.0, th)
    a = np.where(small, 0.5, (1 - np.cos(t)) / t ** 2)
    b = np.where(small, 1 / 6, (t - np.sin(t)) / t ** 3)
    return np.eye(3) + a * W + b * (W @ W)


def projection_derivatives(x: np.ndarray, L: Layout, cam: np.ndarray, ray: np.ndarray):
    """For camera-frame rays (N, 3) through each observation's lens in x: the pixel (N, 2), its
    derivative by the ray (N, 2, 3), by fx, fy, cx, cy (N, 2, 4), and by k1..k_nk (N, 2, nk)."""
    fx, fy, cx, cy = (x[4 * cam + j] for j in range(4))
    k = np.stack([x[L.k_index(cam, j)] for j in range(L.n_k)], 1)
    px, py, pz = ray[:, 0], ray[:, 1], ray[:, 2]
    r = np.maximum(np.hypot(px, py), 1e-12)
    th = np.arctan2(r, pz)
    t2 = th * th
    poly = np.zeros_like(th)
    dpoly = np.zeros_like(th)  # d(theta_d)/d(theta) - 1
    for j in range(L.n_k - 1, -1, -1):
        poly = (poly + k[:, j]) * t2
    for j in range(L.n_k):
        dpoly += (2 * j + 3) * k[:, j] * th ** (2 * j + 2)
    td = th * (1 + poly)
    s = td / r
    uv = np.stack([fx * px * s + cx, fy * py * s + cy], 1)
    rho2 = r * r + pz * pz
    dth = np.stack([pz / rho2 * px / r, pz / rho2 * py / r, -r / rho2], 1)
    dr = np.stack([px / r, py / r, np.zeros_like(r)], 1)
    ds = ((1 + dpoly) / r)[:, None] * dth - (s / r)[:, None] * dr
    J_ray = np.empty((len(r), 2, 3))
    J_ray[:, 0] = fx[:, None] * (px[:, None] * ds)
    J_ray[:, 0, 0] += fx * s
    J_ray[:, 1] = fy[:, None] * (py[:, None] * ds)
    J_ray[:, 1, 1] += fy * s
    J_lens = np.zeros((len(r), 2, 4))
    J_lens[:, 0, 0], J_lens[:, 0, 2] = px * s, 1.0
    J_lens[:, 1, 1], J_lens[:, 1, 3] = py * s, 1.0
    J_k = np.empty((len(r), 2, L.n_k))
    for j in range(L.n_k):
        g = th ** (2 * j + 3) / r
        J_k[:, 0, j], J_k[:, 1, j] = fx * px * g, fy * py * g
    return uv, J_ray, J_lens, J_k


def observation_jacobian(rows: np.ndarray, L: Layout, cam: np.ndarray, J_lens: np.ndarray, J_k: np.ndarray,
                         blocks: list[tuple[np.ndarray, np.ndarray]]) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """COO triplets for the pixel rows of N observations (rows: their first row index; the v row is
    rows + 1): the lens columns, then each (first column (N,), derivative (N, 2, w)) block."""
    R, C, V = [], [], []
    def put(col0, D):
        for j in range(D.shape[2]):
            for a in range(2):
                R.append(rows + a); C.append(col0 + j); V.append(D[:, a, j])
    put(4 * cam, J_lens)
    for j in range(L.n_k):
        for a in range(2):
            R.append(rows + a); C.append(L.k_index(cam, j)); V.append(J_k[:, a, j])
    for col0, D in blocks:
        put(col0, D)
    return np.concatenate(R), np.concatenate(C), np.concatenate(V)


def _jacobian(x: np.ndarray, p: Problem, L: Layout, prior_rows: np.ndarray) -> sp.csr_matrix:
    """`_residuals`' Jacobian, analytically. A shot's pose is R = exp(w) (world -> camera) and centre
    c; the ray is R (X - c)."""
    n = len(p.obs_shot)
    sh = x[L.shot0:L.point0].reshape(-1, 6)
    X = x[L.point0:].reshape(-1, 3)
    Rs = Rotation.from_rotvec(sh[:, :3]).as_matrix()
    Jl = left_jacobian(sh[:, :3])
    R = Rs[p.obs_shot]
    ray = np.einsum("nij,nj->ni", R, X[p.obs_point] - sh[p.obs_shot, 3:])
    cam = p.shot_cam[p.obs_shot]
    _, J_ray, J_lens, J_k = projection_derivatives(x, L, cam, ray)
    d_w = J_ray @ (-skew(ray) @ Jl[p.obs_shot])
    d_c = J_ray @ -R
    d_X = J_ray @ R
    r, c, v = observation_jacobian(2 * np.arange(n), L, cam, J_lens, J_k, [
        (L.shot0 + 6 * p.obs_shot, d_w), (L.shot0 + 6 * p.obs_shot + 3, d_c), (L.point0 + 3 * p.obs_point, d_X)])
    pr_r = 2 * n + np.arange(3 * len(prior_rows))
    pr_c = L.shot0 + 6 * np.repeat(prior_rows, 3) + 3 + np.tile(np.arange(3), len(prior_rows))
    pr_v = np.repeat(1 / p.prior_sd[prior_rows], 3)
    m = 2 * n + 3 * len(prior_rows)
    return sp.csr_matrix((np.concatenate([v, pr_v]), (np.concatenate([r, pr_r]), np.concatenate([c, pr_c]))), shape=(m, L.size))


def _residuals(x: np.ndarray, p: Problem, L: Layout, prior_rows: np.ndarray) -> np.ndarray:
    sh = x[L.shot0:L.point0].reshape(-1, 6)
    X = x[L.point0:].reshape(-1, 3)
    R = Rotation.from_rotvec(sh[:, :3]).as_matrix()[p.obs_shot]  # one rotation per shot, then gathered
    res = pixel_residuals(x, L, p.shot_cam[p.obs_shot], R, sh[p.obs_shot, 3:], X[p.obs_point], p.obs_uv)
    pr = (sh[prior_rows, 3:] - p.prior[prior_rows]) / p.prior_sd[prior_rows, None]
    return np.concatenate([res.ravel(), pr.ravel()])


def _sparsity(p: Problem, L: Layout, prior_rows: np.ndarray) -> sp.csr_matrix:
    n = len(p.obs_shot)
    cam = p.shot_cam[p.obs_shot]
    cols = [4 * cam, 4 * cam + 1, 4 * cam + 2, 4 * cam + 3]
    cols += [L.k_index(cam, j) for j in range(L.n_k)]
    cols += [L.shot0 + 6 * p.obs_shot + j for j in range(6)]
    cols += [L.point0 + 3 * p.obs_point + j for j in range(3)]
    C = np.stack(cols, 1)  # (n, ncol)
    rows = np.repeat(np.arange(n), C.shape[1])
    r_all = np.concatenate([2 * rows, 2 * rows + 1])
    c_all = np.concatenate([C.ravel(), C.ravel()])
    pr_r = 2 * n + np.arange(3 * len(prior_rows))
    pr_c = (L.shot0 + 6 * np.repeat(prior_rows, 3) + 3 + np.tile(np.arange(3), len(prior_rows)))
    m = 2 * n + 3 * len(prior_rows)
    data = np.ones(len(r_all) + len(pr_r), dtype=np.int8)
    return sp.csr_matrix((data, (np.concatenate([r_all, pr_r]), np.concatenate([c_all, pr_c]))), shape=(m, L.size))


def start_lenses(p: Problem, shape: str, n_k: int = 4) -> list[KannalaBrandt]:
    """Starting intrinsics: the reconstruction's own (`reconstruction`), or each camera's focal and
    centre with k fitted to a named shape (`equidistant`, `stereographic`, ...) over 0-70 deg."""
    if shape == "reconstruction":
        return list(p.start)
    a = NAMED_SHAPES[shape]
    th = np.linspace(1e-3, np.radians(70), 200)
    target = shape_radius(a, th) / th - 1  # theta_d / theta - 1 = sum k_j theta^(2j)
    A = np.stack([th ** (2 * (j + 1)) for j in range(n_k)], 1)
    k = np.linalg.lstsq(A, target, rcond=None)[0]
    k = tuple(k) + (0.0,) * (4 - n_k)
    return [KannalaBrandt(lz.width, lz.height, lz.fx, lz.fy, lz.cx, lz.cy, k) for lz in p.start]


@dataclass
class Fit:
    problem: Problem  # what was fitted: the input less the observations rejected in the fit
    mode: str
    start: str
    n_k: int
    layout: Layout
    x: np.ndarray
    lenses: list[KannalaBrandt]
    residual_px: np.ndarray  # (N,) per-observation reprojection distance at the solution
    theta: np.ndarray  # (N,) off-axis angle at the solution
    status: int  # 1 converged, 0 stopped at the iteration cap
    message: str
    iterations: int
    seconds: float
    jac: sp.csr_matrix
    n_prior_rows: int


def adjust(p: Problem, mode: str = "pooled", n_k: int = 4, start: str = "reconstruction",
           reject_sigma: float = 5.0, max_iter: int = 300, use_priors: bool = True) -> Fit:
    """Bundle adjustment; `mode` is "pooled" or "individual" distortion. `p` is not changed.

    Plain least squares, then every observation further than `reject_sigma` robust sigmas from its
    projection is left out and the fit repeated from where it stopped; the result's `problem` is
    what was fitted, with the rejection counted in its `dropped`. A robust loss instead (Cauchy at a
    few px) all but stops the solver when it starts tens of px out, as an equidistant start does at
    the frame edges."""
    first = _adjust_once(p, mode, n_k, start, max_iter, use_priors, start_lenses(p, start, n_k))
    sigma = float(np.median(first.residual_px)) / 1.1774
    bad = first.residual_px > reject_sigma * sigma
    L = first.layout
    sh = first.x[L.shot0:L.point0].reshape(-1, 6)
    q = replace(p, rotvec=sh[:, :3].copy(), centre=sh[:, 3:].copy(), points=first.x[L.point0:].reshape(-1, 3).copy(),
                obs_shot=p.obs_shot[~bad], obs_point=p.obs_point[~bad], obs_uv=p.obs_uv[~bad],
                dropped={**p.dropped, "observations_rejected_in_fit": int(bad.sum()), "reject_threshold_px": reject_sigma * sigma})
    if not bad.any():
        return replace(first, problem=q)
    return _adjust_once(q, mode, n_k, start, max_iter, use_priors, first.lenses)


def _adjust_once(p: Problem, mode: str, n_k: int, start: str, max_iter: int, use_priors: bool,
                 lenses: list[KannalaBrandt]) -> Fit:
    assert mode in ("pooled", "individual"), mode
    L = Layout(len(p.cameras), n_k, mode == "pooled", len(p.shots), len(p.points))
    x0 = _pack(p, L, lenses)
    prior_rows = np.flatnonzero(np.isfinite(p.prior_sd) & np.all(np.isfinite(p.prior), 1)) if use_priors \
        else np.zeros(0, dtype=np.int64)
    t0 = time.time()
    x, J, status, message, iters = _levenberg_marquardt(
        lambda v: _residuals(v, p, L, prior_rows), x0, _sparsity(p, L, prior_rows), L, max_iter,
        jac_fn=lambda v: _jacobian(v, p, L, prior_rows))
    secs = time.time() - t0
    n = len(p.obs_shot)
    res = _residuals(x, p, L, prior_rows)[:2 * n].reshape(-1, 2)
    lenses_out = unpack_lenses(p, L, x)
    sh = x[L.shot0:L.point0].reshape(-1, 6)
    X = x[L.point0:].reshape(-1, 3)
    Rm = Rotation.from_rotvec(sh[:, :3]).as_matrix()[p.obs_shot]
    _, th = _project(lenses_out, p.shot_cam[p.obs_shot], Rm, sh[p.obs_shot, 3:], X[p.obs_point])
    return Fit(p, mode, start, n_k, L, x, lenses_out, np.linalg.norm(res, axis=1), th, status,
               message, iters, secs, J, 3 * len(prior_rows))


def _point_blocks(H: sp.spmatrix, n_point: int) -> np.ndarray:
    """The 3x3 diagonal blocks of the point-point part of a Hessian (points only couple to themselves)."""
    H = H.tocoo()
    pi, pj = H.row // 3, H.col // 3
    same = pi == pj
    blocks = np.zeros((n_point, 3, 3))
    np.add.at(blocks, (pi[same], H.row[same] % 3, H.col[same] % 3), H.data[same])
    return blocks


def _schur_step(J: sp.csr_matrix, r: np.ndarray, L: Layout, lam: float) -> np.ndarray:
    """One damped Gauss-Newton step, H + lam diag(H), with the points eliminated: the reduced
    system is the lens and shot parameters only, solved dense, then the points back-substituted."""
    H = (J.T @ J).tocsc()
    g = J.T @ r
    d = H.diagonal() * lam + 1e-12
    a, b = slice(0, L.point0), slice(L.point0, L.size)
    Haa = H[a, a].toarray() + np.diag(d[a])
    Hab = H[a, b].tocsr()
    blocks = _point_blocks(H[b, b], L.n_point)
    idx = np.arange(L.n_point)
    for j in range(3):
        blocks[idx, j, j] += d[L.point0 + 3 * idx + j]
    inv = np.linalg.inv(blocks)
    Binv = sp.block_diag(list(inv), format="csr")
    HabB = (Hab @ Binv).tocsr()
    S = Haa - (HabB @ Hab.T).toarray()
    rhs = -(g[a] - HabB @ g[b])
    da = np.linalg.solve(S, rhs)
    db = Binv @ (-g[b] - Hab.T @ da)
    return np.concatenate([da, db])


def _levenberg_marquardt(fun, x0: np.ndarray, sparsity: sp.csr_matrix, L: Layout, max_iter: int,
                         ftol: float = 1e-6, max_rejects: int = 6, jac_fn=None) -> tuple[np.ndarray, sp.csr_matrix, int, str, int]:
    """Plain least squares by Levenberg-Marquardt with Schur-complement steps. The Jacobian is
    `jac_fn(x)` when given, else by forward differences over `sparsity`'s column groups.
    -> (x, J at x, status, message, iterations);
    status 1 converged, 0 stopped at `max_iter`.

    Converged is an accepted step that lowers the cost by less than `ftol` of it, or `max_rejects`
    rejected steps in a row. On the 2026-11-07 crash stills the cost settles in about 6 steps and
    then moves by parts in 1e6-1e8, alternately up and down, with lens steps of 1e-3 px: the
    forward-difference Jacobian's noise, not progress."""
    # scipy's private finite-difference helpers (what least_squares uses for jac_sparsity): not a
    # public interface, so a scipy upgrade in the notebook image can move them.
    from scipy.optimize._numdiff import approx_derivative, group_columns

    if jac_fn is not None:
        jac = lambda v, f0: jac_fn(v)
    else:
        groups = group_columns(sparsity)
        jac = lambda v, f0: sp.csr_matrix(approx_derivative(fun, v, method="2-point", f0=f0, sparsity=(sparsity, groups)))
    x = x0.copy()
    r = fun(x)
    cost = float(r @ r)
    J = jac(x, r)
    lam = 1e-3
    rejects = 0
    for it in range(1, max_iter + 1):
        step = _schur_step(J, r, L, lam)
        x_new = x + step
        r_new = fun(x_new)
        cost_new = float(r_new @ r_new)
        if np.isfinite(cost_new) and cost_new < cost:
            rel = (cost - cost_new) / cost
            x, r, cost = x_new, r_new, cost_new
            lam = max(lam / 3, 1e-9)
            rejects = 0
            J = jac(x, r)
            if rel < ftol:
                return x, J, 1, f"relative cost change {rel:.1e} < {ftol:g}", it
        else:
            lam *= 5
            rejects += 1
            if rejects >= max_rejects:
                return x, J, 1, f"{rejects} steps in a row did not lower the cost", it
    return x, J, 0, f"stopped at {max_iter} iterations", max_iter


# --- what the fit determined -------------------------------------------------------------------


def lens_param_names(fit: Fit) -> list[str]:
    names = []
    for lab in fit.problem.labels:
        names += [f"{lab} fx", f"{lab} fy", f"{lab} cx", f"{lab} cy"]
    if fit.layout.pooled:
        names += [f"k{j + 1}" for j in range(fit.n_k)]
    else:
        for lab in fit.problem.labels:
            names += [f"{lab} k{j + 1}" for j in range(fit.n_k)]
    return names


def marginal_information(fit: Fit) -> np.ndarray:
    """Information matrix of the lens parameters alone, in units of the robust residual variance,
    with points and then shot poses eliminated (Schur complement). Dense in the shots: memory is
    (6 S)^2 doubles, about 290 MB at 1000 shots."""
    L = fit.layout
    J = fit.jac
    n_obs_rows = J.shape[0] - fit.n_prior_rows
    # Robust per-axis sigma of the image residuals: the median of a 2-D Gaussian's norm is
    # 1.1774 sigma. Prior rows are already in units of their own sd and are left as they are.
    sigma = float(np.median(fit.residual_px)) / 1.1774
    w = np.ones(J.shape[0])
    w[:n_obs_rows] = 1 / sigma
    J = sp.diags(w) @ J
    H = (J.T @ J).tocsc()
    a = slice(0, L.point0)
    b = slice(L.point0, L.size)
    Haa = H[a, a].toarray()
    Hab = H[a, b].tocsr()
    Hbb = H[b, b]
    # Point blocks are 3x3 and independent: invert each (pseudo-inverse, since a point seen along
    # nearly parallel rays has a near-singular block).
    inv = np.linalg.pinv(_point_blocks(Hbb, L.n_point), rcond=1e-10, hermitian=True)
    Hbb_inv = sp.block_diag(list(inv), format="csr")
    S1 = Haa - (Hab @ Hbb_inv @ Hab.T).toarray()
    l = slice(0, L.n_lens)
    s = slice(L.n_lens, L.point0)
    Sss = S1[s, s]
    w, V = np.linalg.eigh(Sss)
    keep = w > w.max() * 1e-12
    Sss_inv = (V[:, keep] / w[keep]) @ V[:, keep].T
    M = S1[l, l] - S1[l, s] @ Sss_inv @ S1[s, l]
    return (M + M.T) / 2


@dataclass
class Determination:
    names: list[str]
    sd: np.ndarray  # per parameter, NaN where an undetermined direction loads on it
    weak: list[dict]  # undetermined directions: eigenvalue ratio and the parameters they load on
    cov: np.ndarray  # pseudo-inverse over the determined subspace


def determination(fit: Fit, rel_floor: float = 1e-8) -> Determination:
    """Which lens directions the data pinned. Parameters are first scaled to unit diagonal so the
    eigenvalues compare like with like; a direction under `rel_floor` of the largest is
    undetermined, reported with its loadings, and every parameter it loads on (|loading| > 0.1)
    gets no standard deviation."""
    M = marginal_information(fit)
    names = lens_param_names(fit)
    d = np.sqrt(np.maximum(np.diag(M), 1e-300))
    Ms = M / np.outer(d, d)
    w, V = np.linalg.eigh(Ms)
    weak_mask = w < w.max() * rel_floor
    weak = []
    blind = np.zeros(len(names), dtype=bool)
    for i in np.flatnonzero(weak_mask):
        v = V[:, i]
        load = np.flatnonzero(np.abs(v) > 0.1)
        blind[load] = True
        weak.append({"eigen_ratio": float(w[i] / w.max()),
                     "loads_on": {names[j]: round(float(v[j]), 3) for j in load[np.argsort(-np.abs(v[load]))]}})
    good = ~weak_mask
    cov_s = (V[:, good] / w[good]) @ V[:, good].T
    cov = cov_s / np.outer(d, d)
    sd = np.sqrt(np.maximum(np.diag(cov), 0))
    sd[blind] = np.nan
    return Determination(names, sd, weak, cov)


def radius_px(lens: KannalaBrandt, deg: np.ndarray) -> np.ndarray:
    th = np.radians(np.asarray(deg, dtype=np.float64))
    return lens.fx * lens.theta_d(th)


def radius_sd_px(fit: Fit, det: Determination, cam: int, deg: np.ndarray) -> np.ndarray:
    """Standard deviation of r(theta) for one camera, by first-order propagation through f and k.
    NaN where an undetermined direction loads on f or k of this camera."""
    L = fit.layout
    lz = fit.lenses[cam]
    th = np.radians(np.asarray(deg, dtype=np.float64))
    idx = [4 * cam] + [int(L.k_index(np.array(cam), j)) for j in range(L.n_k)]
    G = np.zeros((len(th), len(idx)))
    G[:, 0] = lz.theta_d(th)
    for j in range(L.n_k):
        G[:, 1 + j] = lz.fx * th ** (2 * j + 3)
    C = det.cov[np.ix_(idx, idx)]
    out = np.sqrt(np.maximum(np.einsum("ij,jk,ik->i", G, C, G), 0))
    if np.isnan(det.sd[idx]).any():
        out[:] = np.nan
    return out


def family_fit(lens: KannalaBrandt, max_deg: float) -> dict:
    """Best a on the one-parameter family over 0..max_deg, with each named shape's RMS (px) at
    its own best focal length, against this lens's r(theta)."""
    th = np.radians(np.linspace(0.5, max_deg, 200))
    r = lens.fx * lens.theta_d(th)

    def rms_at(a: float) -> tuple[float, float]:
        g = shape_radius(a, th)
        f = float(g @ r / (g @ g))
        return float(np.sqrt(np.mean((r - f * g) ** 2))), f

    grid = np.linspace(-1, 1, 401)
    errs = [rms_at(a)[0] for a in grid]
    best = float(grid[int(np.argmin(errs))])
    return {"a": best, "rms_px": rms_at(best)[0], "focal_px": rms_at(best)[1], "over_deg": max_deg,
            "named_rms_px": {k: rms_at(v)[0] for k, v in NAMED_SHAPES.items()}}
