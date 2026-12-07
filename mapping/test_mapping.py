"""Tests for the mapping code shared by campod flights and the sim. No pytest:
`python3 mapping/test_mapping.py`.

Each pins a way the lens model or the lens fit could be confidently wrong: a projection that does
not invert, a field of view that does not follow from the focal length, a fit that misses a known
lens or reports an error bar on a direction it cannot see.
"""

from __future__ import annotations

import pathlib
import sys

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))  # the repo root: test.sh runs this from its own directory
from mapping import lens_calibration as lc  # noqa: E402
from mapping.lens import KannalaBrandt  # noqa: E402


def test_lens_round_trip() -> None:
    lens = KannalaBrandt(400, 300, 180.0, 181.0, 203.0, 148.0, (0.05, -0.02, 0.004, -0.001))
    uv = np.stack(np.meshgrid(np.linspace(0, 400, 9), np.linspace(0, 300, 7)), -1).reshape(-1, 2)
    rays, _ = lens.unproject(uv)
    assert np.allclose(np.linalg.norm(rays, axis=1), 1)
    assert np.allclose(lens.project(rays), uv, atol=1e-6)


def test_equidistant_fov() -> None:
    lens = KannalaBrandt(4608, 2592, 2200.0, 2200.0, 2304.0, 1296.0)
    fov = lens.fov_deg()
    assert abs(fov["h"] - np.degrees(4608 / 2200)) < 1e-6
    assert abs(fov["v"] - np.degrees(2592 / 2200)) < 1e-6


def _calibration_problem(seed: int = 1, noise_px: float = 0.5):
    """Three cameras on a vehicle that climbs and turns in steps over uneven ground, seeing a lens
    between equidistant and stereographic; observations with Gaussian noise. -> (Problem, true lenses)."""
    from scipy.spatial.transform import Rotation

    rng = np.random.default_rng(seed)
    th =np.linspace(1e-3, np.radians(70), 200)
    A = np.stack([th ** (2 * (j + 1)) for j in range(4)], 1)
    k = tuple(np.linalg.lstsq(A, lc.shape_radius(0.27, th) / th - 1, rcond=None)[0])
    truth = [KannalaBrandt(4608, 2592, f, f, 2304 + dx, 1296 + dy, k)
             for f, dx, dy in ((2080, 96, 60), (2070, 70, 35), (2060, 150, 48))]
    pts = np.column_stack([rng.uniform(-25, 25, 900), rng.uniform(-25, 25, 900), rng.uniform(0, 3, 900)])
    shots, cam, rv, ctr = [], [], [], []
    for step, (h, yaw) in enumerate([(h, y) for h in (6.0, 10.0, 14.0) for y in range(0, 360, 30)]):
        body = Rotation.from_euler("z", yaw, degrees=True)
        for c, az in enumerate((45, 135, 225)):
            # camera looks out at azimuth az, 56 deg below the horizon; OpenCV frame
            look = Rotation.from_euler("zy", [az, 56], degrees=True)
            z = (body * look).apply([1, 0, 0])
            x = np.cross(z, [0, 0, 1.0]); x /= np.linalg.norm(x)
            y = np.cross(z, x)
            R_cw = np.stack([x, y, z])  # rows: camera axes in world
            shots.append(f"cam{c}_{step:03d}"); cam.append(c)
            rv.append(Rotation.from_matrix(R_cw).as_rotvec()); ctr.append([0.3 * step % 2, 0.0, h])
    rv, ctr, cam = np.array(rv), np.array(ctr), np.array(cam)
    o_s, o_p, o_uv = [], [], []
    for s in range(len(shots)):
        R = Rotation.from_rotvec(rv[s]).as_matrix()
        ray = (pts - ctr[s]) @ R.T
        uv = truth[cam[s]].project(ray)
        thp = np.arctan2(np.hypot(ray[:, 0], ray[:, 1]), ray[:, 2])
        ok = (ray[:, 2] > 0) & (thp < np.radians(72)) & (uv[:, 0] >= 0) & (uv[:, 0] < 4608) & (uv[:, 1] >= 0) & (uv[:, 1] < 2592)
        for j in np.flatnonzero(ok):
            o_s.append(s); o_p.append(j); o_uv.append(uv[j] + rng.normal(0, noise_px, 2))
    start = [KannalaBrandt(4608, 2592, 2140.0, 2140.0, 2304.0, 1296.0) for _ in truth]  # equidistant, f +3%
    p = lc.Problem(
        cameras=["c0", "c1", "c2"], labels=["cam0", "cam1", "cam2"], start=start, shots=shots,
        shot_cam=cam.astype(np.int32),
        rotvec=rv + rng.normal(0, 0.003, rv.shape), centre=ctr + rng.normal(0, 0.05, ctr.shape),
        prior=ctr + rng.normal(0, 0.03, ctr.shape), prior_sd=np.full(len(shots), 0.03),
        points=pts + rng.normal(0, 0.1, pts.shape), point_ids=np.arange(len(pts)),
        obs_shot=np.array(o_s), obs_point=np.array(o_p), obs_uv=np.array(o_uv))
    return p, truth


def test_lens_calibration_recovers_a_known_lens() -> None:
    """From an equidistant start 3% long in focal length, the pooled fit lands on the true curve
    within its own error bars wherever the observations reach, and the shape family reads back."""

    p, truth = _calibration_problem()
    fit = lc.adjust(p, mode="pooled", n_k=4, max_iter=200)
    det = lc.determination(fit)
    reach = np.degrees(np.percentile(fit.theta, 99))
    deg = np.linspace(5, reach, 12)
    for c in range(3):
        err = lc.radius_px(fit.lenses[c], deg) - lc.radius_px(truth[c], deg)
        sd = lc.radius_sd_px(fit, det, c, deg)
        assert np.all(np.isfinite(sd)), (c, sd)
        assert np.all(np.abs(err) < np.maximum(4 * sd, 0.5)), (c, err, sd)
        for name, got, want in (("cx", fit.lenses[c].cx, truth[c].cx), ("cy", fit.lenses[c].cy, truth[c].cy),
                                ("fx", fit.lenses[c].fx, truth[c].fx), ("fy", fit.lenses[c].fy, truth[c].fy)):
            s = det.sd[det.names.index(f"cam{c} {name}")]
            assert abs(got - want) < 4 * s, (c, name, got - want, s)
    fam = lc.family_fit(fit.lenses[0], reach)
    assert abs(fam["a"] - 0.27) < 0.03, fam
    assert np.median(fit.residual_px) < 1.0


def test_lens_calibration_names_a_direction_it_cannot_see() -> None:
    """With each camera given its own distortion, a camera whose observations all lie within 20 deg
    of its axis cannot fix k4 (which scales theta^9): that direction must be reported undetermined
    rather than given an error bar, while another camera's focal length stays determined."""
    from scipy.spatial.transform import Rotation

    p, _ = _calibration_problem(seed=2)
    near = np.zeros(len(p.obs_shot), dtype=bool)
    for s in np.flatnonzero(p.shot_cam == 2):
        m = p.obs_shot == s
        R = Rotation.from_rotvec(p.rotvec[s]).as_matrix()
        ray = (p.points[p.obs_point[m]] - p.centre[s]) @ R.T
        near[np.flatnonzero(m)[np.arctan2(np.hypot(ray[:, 0], ray[:, 1]), ray[:, 2]) > np.radians(20)]] = True
    keep = ~near
    p.obs_shot, p.obs_point, p.obs_uv = p.obs_shot[keep], p.obs_point[keep], p.obs_uv[keep]
    fit = lc.adjust(p, mode="individual", n_k=4, max_iter=100)
    det = lc.determination(fit)
    i = det.names.index("cam2 k4")
    assert np.isnan(det.sd[i]), (det.sd[i], det.weak)
    assert np.isfinite(det.sd[det.names.index("cam0 fx")])


def test_lens_calibration_leaves_its_input_alone() -> None:
    """The fit drops outliers from what it fits, never from the Problem it was given: a second fit
    from the same Problem must start from the same observations and poses."""
    p, _ = _calibration_problem(seed=3)
    p.obs_uv[:5] += 50.0  # five clear outliers, for the rejection to remove
    before = {k: np.copy(getattr(p, k)) for k in ("obs_shot", "obs_point", "obs_uv", "rotvec", "centre", "points")}
    dropped = dict(p.dropped)
    fit = lc.adjust(p, max_iter=50)
    assert fit.problem.dropped["observations_rejected_in_fit"] >= 5
    for k, v in before.items():
        assert np.array_equal(getattr(p, k), v), k
    assert p.dropped == dropped


def test_flight_prior_interpolates_between_edges_and_turns_the_lever() -> None:
    """Between two CAM edges a still's prior is the FC position interpolated by the fraction of the
    second it falls at, plus the camera's offset turned by the attitude: yawed 90 deg, an offset
    1 m forward is 1 m east. Across a missed edge there is no prior."""
    import pandas as pd

    from mapping.flight_priors import CamTrack, camera_position

    lat0 = 40.5
    m_per_deg_lat = 111_000.0
    cam = pd.DataFrame({"TimeUS": [10e6, 11e6, 12e6, 15e6], "Lat": [lat0, lat0 + 1 / m_per_deg_lat, lat0 + 2 / m_per_deg_lat, lat0 + 3 / m_per_deg_lat],
                        "Lng": [-80.0] * 4, "Alt": [300.0, 302.0, 304.0, 306.0], "R": [0.0] * 4, "P": [0.0] * 4, "Y": [90.0] * 4})
    track = CamTrack(cam)
    lla, attitude, w = track.pose(10.25)
    assert abs(w - 0.25) < 1e-9 and abs(lla[2] - 300.5) < 1e-9
    (lat, lon, alt), lever = camera_position(lla, attitude, np.array([1.0, 0.0, 0.0]))
    assert np.allclose(lever, [0.0, 1.0, 0.0], atol=1e-9)  # NED: east
    assert abs((lon - lla[1]) * 111_320 * np.cos(np.radians(lat0)) - 1.0) < 0.01
    assert abs(lat - lla[0]) < 1e-9 and abs(alt - lla[2]) < 1e-9
    assert track.pose(13.0) is None  # 12 -> 15 s is a missed edge
    assert track.pose(9.0) is None and track.pose(16.0) is None


def main() -> None:
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    for t in tests:
        t()
        print("ok", t.__name__)


if __name__ == "__main__":
    main()
