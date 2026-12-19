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


def test_flight_prior_turns_the_lever_by_the_attitude() -> None:
    """A still's prior is the FC position plus the camera's offset turned by the attitude: yawed
    90 deg, an offset 1 m forward is 1 m east."""
    import pandas as pd

    from mapping.flight_priors import FcTrack, camera_position

    lat0 = 40.5
    t = np.arange(0, 2.0001, 0.04)
    pos = pd.DataFrame({"TimeUS": t * 1e6, "Lat": lat0 + 0 * t, "Lng": -80.0 + 0 * t, "Alt": 300 + 2 * t})
    xk = pd.DataFrame({"TimeUS": t * 1e6, "C": 0, "Roll": 0 * t, "Pitch": 0 * t, "Yaw": 90 + 0 * t})
    lla, attitude = FcTrack(pos, xk).pose(0.25)
    assert abs(lla[2] - 300.5) < 1e-9
    (lat, lon, alt), lever = camera_position(lla, attitude, np.array([1.0, 0.0, 0.0]))
    assert np.allclose(lever, [0.0, 1.0, 0.0], atol=1e-9)  # NED: east
    assert abs((lon - lla[1]) * 111_320 * np.cos(np.radians(lat0)) - 1.0) < 0.01
    assert abs(lat - lla[0]) < 1e-9 and abs(alt - lla[2]) < 1e-9


def test_flight_prior_pose_comes_from_pos_and_xkf1() -> None:
    """The prior's pose is POS's position and XKF1's attitude at the still's time, interpolated
    between their own samples; no sample within 0.2 s on either side gives no pose."""
    import pandas as pd

    from mapping.flight_priors import FcTrack

    t = np.arange(0, 2.0001, 0.04)
    pos = pd.DataFrame({"TimeUS": t * 1e6, "Lat": 40.5 + t * 1e-5, "Lng": -80.0 + 0 * t, "Alt": 300 + t})
    xk = pd.DataFrame({"TimeUS": t * 1e6, "C": 0, "Roll": 0 * t, "Pitch": 0 * t, "Yaw": 10 * t})
    fc = FcTrack(pos, xk)
    lla, att = fc.pose(1.01)
    assert abs(lla[0] - (40.5 + 1.01e-5)) < 1e-12 and abs(lla[2] - 301.01) < 1e-9
    assert abs(att.as_euler("ZYX", degrees=True)[0] - 10.1) < 1e-6
    assert fc.pose(2.5) is None
    gap = pos[(pos.TimeUS < 0.9e6) | (pos.TimeUS > 1.3e6)]
    assert FcTrack(gap, xk).pose(1.1) is None


def test_mount_angles_invert_mount_rotation() -> None:
    from mapping.rig_calibration import mount_angles
    from mapping.sim.rig import mount_rotation

    for a, d, r in [(45, 69.5, 0), (315, 60, 3), (151, 66, -2.5), (200, 89, 1)]:
        assert np.allclose(mount_angles(mount_rotation(a, d, r)), (a, d, r), atol=1e-6), (a, d, r)


def _rig_problem(seed: int = 3, lateral_m: float = 0.0):
    """A hover rotation: 24 captures stepping in yaw with a little roll and pitch, three pods at
    as-built-like mounts, the FC's attitude off by 0.2 deg (roll, pitch) and 1 deg (yaw) and its
    position by 2 cm at each capture, 0.5 px noise; the starting rig is 2 deg (about each optical axis)
    and 2 cm out. `lateral_m` moves every other capture that far east, a lateral leg.
    -> (RigProblem, truth: R_bc, t_b, and x at the true parameters)."""
    from scipy.spatial.transform import Rotation

    from mapping import rig_calibration as rc
    from mapping.sim.rig import attitude_flu_enu, mount_rotation

    rng = np.random.default_rng(seed)
    lens = KannalaBrandt(4608, 2592, 2100.0, 2100.0, 2304.0, 1296.0, (0.02, -0.004, 0.0, 0.0))
    true_m = [(33.5, 70.8, -3.8, (0.10, -0.05, -0.03)), (151.3, 66.1, 2.4, (-0.10, -0.05, -0.03)), (336.6, 70.5, -1.1, (0.10, 0.05, -0.03))]
    R_bc = np.stack([mount_rotation(a, d, r) for a, d, r, _ in true_m])
    t_b = np.array([t for *_, t in true_m])
    pts = np.column_stack([rng.uniform(-30, 30, 3000), rng.uniform(-30, 30, 3000), rng.uniform(0, 2, 3000)])
    caps = [(rng.normal(0, 2), rng.normal(0, 2), y) for y in range(0, 360, 15)]
    shots, scap, scam, Rwb_fc, pwb_fc, Rwb_true, pwb_true = [], [], [], [], [], [], []
    o_shot, o_pt, o_uv, errs = [], [], [], []
    for ci, (ro, pi, ya) in enumerate(caps):
        Rwb = attitude_flu_enu(ro, pi, ya)
        pwb = np.array([lateral_m * (ci % 2), 0.0, 12.0]) + rng.normal(0, 0.1, 3)
        err = Rotation.from_euler("xyz", rng.normal(0, [0.2, 0.2, 1.0]), degrees=True).as_matrix()
        perr = rng.normal(0, 0.02, 3)  # one FC error per capture: the pods' stills share the EKF's solution
        errs.append(err)
        for k in range(3):
            R_cw = (Rwb @ R_bc[k]).T
            ray = (pts - (pwb + Rwb @ t_b[k])) @ R_cw.T
            th = np.arctan2(np.hypot(ray[:, 0], ray[:, 1]), ray[:, 2])
            uv = lens.project(ray)
            ok = (th < np.radians(65)) & (uv[:, 0] > 0) & (uv[:, 0] < 4608) & (uv[:, 1] > 0) & (uv[:, 1] < 2592)
            s = len(shots)
            shots.append(f"campod-{'nsn'[k]}{'eew'[k]}_{ci:08d}_x.jpg"); scap.append(ci); scam.append(k)
            Rwb_fc.append(Rwb @ err); Rwb_true.append(Rwb)
            pwb_fc.append(pwb + perr); pwb_true.append(pwb)
            o_shot += [s] * ok.sum(); o_pt += list(np.flatnonzero(ok)); o_uv.append(uv[ok] + rng.normal(0, 0.5, (ok.sum(), 2)))
    o_shot, o_pt, o_uv = np.array(o_shot), np.array(o_pt), np.concatenate(o_uv)
    seen = np.bincount(o_pt, minlength=len(pts)) >= 2
    m = seen[o_pt]
    new = np.cumsum(seen) - 1
    S = len(shots)
    base = lc.Problem(cameras=["ne", "se", "nw"], labels=["campod-ne", "campod-se", "campod-nw"], start=[lens] * 3,
                      shots=shots, shot_cam=np.array(scam), rotvec=np.zeros((S, 3)), centre=np.zeros((S, 3)),
                      prior=np.full((S, 3), np.nan), prior_sd=np.full(S, np.nan),
                      points=pts[seen] + rng.normal(0, 0.05, (seen.sum(), 3)), point_ids=np.flatnonzero(seen),
                      obs_shot=o_shot[m], obs_point=new[o_pt[m]], obs_uv=o_uv[m])
    off = np.stack([Rotation.from_rotvec(np.radians(2) * R_bc[k][:, 2] @ R_bc[k]).as_matrix() for k in range(3)])
    q = rc.RigProblem(base, np.array(scap), list(range(len(caps))), np.stack(Rwb_fc), np.stack(pwb_fc),
                      R_bc @ off, t_b + [0.02, -0.02, 0.0])
    # x at the truth, in the fit's layout (pooled k, n_k 4)
    L = rc.RigLayout(3, 4, True, S, len(base.points), n_cap=len(caps))
    x = np.zeros(L.size)
    for c in range(3):
        x[4 * c:4 * c + 4] = lens.fx, lens.fy, lens.cx, lens.cy
    x[L.k0:L.k0 + 4] = lens.k
    x[L.rig0:L.cap0] = np.hstack([[Rotation.from_matrix(q.R_bc0[k].T @ R_bc[k]).as_rotvec() for k in range(3)], t_b]).ravel()
    first = [scap.index(c) for c in range(len(caps))]
    d_rot = [Rotation.from_matrix(errs[c].T).as_rotvec() for c in range(len(caps))]
    d_pos = [pwb_true[first[c]] - pwb_fc[first[c]] for c in range(len(caps))]
    x[L.cap0:L.point0] = np.hstack([d_rot, d_pos]).ravel()
    x[L.point0:] = pts[seen].ravel()
    return q, {"R_bc": R_bc, "t_b": t_b, "x": x, "layout": L}


def test_rig_calibration_recovers_known_mounts() -> None:
    """With a 10 m lateral leg the fit must come back to every mount within 0.2 deg and the
    horizontal lever arms within 1 cm, from a rig started 2 deg and 2 cm out (it gives about 0.05
    deg and 1 mm). Without one -- a pure hover -- the pods' mounts relative to each other and the
    lever arms are as good, but a rotation of all of them about the vertical is weakly held: it
    trades against a rotation of the whole scene, which only the cameras' positions pin, and those
    span little more than the rig (0.74 deg off on this seed)."""
    from scipy.spatial.transform import Rotation

    from mapping import rig_calibration as rc

    for lateral, max_mount in ((10.0, 0.2), (0.0, None)):
        q, truth = _rig_problem(lateral_m=lateral)
        fit = rc.adjust(q)
        R, Rt = fit.R_bc, truth["R_bc"]
        for k in range(3):
            rel = np.degrees(Rotation.from_matrix((R[0].T @ R[k]).T @ (Rt[0].T @ Rt[k])).magnitude())
            assert rel < 0.05, (lateral, k, rel)
            assert np.all(np.abs(fit.t_b[k, :2] - truth["t_b"][k, :2]) < 0.01), (lateral, k, fit.t_b[k], truth["t_b"][k])
            if max_mount is not None:
                ang = np.degrees(Rotation.from_matrix(R[k].T @ Rt[k]).magnitude())
                assert ang < max_mount, (lateral, k, ang)
        assert np.median(fit.residual_px) < 1.0, np.median(fit.residual_px)


def test_analytic_jacobians_match_finite_differences() -> None:
    """The free fit's and the rig fit's analytic Jacobians against central differences, column by
    column, near (not at) the true parameters."""
    from scipy.optimize._numdiff import approx_derivative, group_columns

    from mapping import rig_calibration as rc

    def check(J, fun, x, S):
        # Per column, the largest difference over the largest numeric entry, kept sparse: dense, the
        # two Jacobians took 26.8 GiB, past the CI runner's memory.
        Jn = approx_derivative(fun, x, method="3-point", sparsity=(S, group_columns(S))).tocsc()
        diff = abs(J.tocsc() - Jn).max(axis=0).toarray().ravel()
        scale = abs(Jn).max(axis=0).toarray().ravel() + 1e-9
        rel = (diff / scale).max()
        assert rel < 1e-6, rel

    p, truth = _calibration_problem()
    for mode in ("pooled", "individual"):
        L = lc.Layout(len(p.cameras), 4, mode == "pooled", len(p.shots), len(p.points))
        x = lc._pack(p, L, list(truth)) + np.random.default_rng(0).normal(0, 1e-3, L.size)
        pr = np.flatnonzero(np.isfinite(p.prior_sd) & np.all(np.isfinite(p.prior), 1))
        check(lc._jacobian(x, p, L, pr), lambda v: lc._residuals(v, p, L, pr), x, lc._sparsity(p, L, pr))
    q, truth = _rig_problem(lateral_m=10.0)
    L, sig = truth["layout"], rc.Sigmas()
    x = truth["x"] + np.random.default_rng(1).normal(0, 1e-3, L.size)
    check(rc._jacobian(x, q, L, sig), lambda v: rc._residuals(v, q, L, sig), x, rc._sparsity(q, L))


def test_still_xmp_lands_where_odm_reads_it() -> None:
    """The speed attributes go in as XMP after the Exif segment, the JPEG still decodes with its Exif,
    and the attributes read back as ODM reads them (an rdf:Description's @prefix:Name)."""
    import io
    import re

    from PIL import Image

    from mapping.write_still_xmp import with_xmp

    buf = io.BytesIO()
    exif = Image.Exif(); exif[271] = "Arducam"; exif[272] = "campod-ne"
    Image.new("RGB", (64, 32), (90, 120, 60)).save(buf, "JPEG", exif=exif.tobytes())
    attrs = {"drone-dji:FlightXSpeed": -2.73, "drone-dji:FlightYSpeed": -1.139, "drone-dji:FlightZSpeed": -0.018}
    out = with_xmp(buf.getvalue(), attrs)
    im = Image.open(io.BytesIO(out)); im.load()
    assert im.size == (64, 32) and im.getexif()[272] == "campod-ne"
    assert out.find(b"Exif") < out.find(b"<x:xmpmeta")
    xmp = out[out.find(b"<x:xmpmeta"):out.find(b"</x:xmpmeta") + 12].decode()
    got = dict(re.findall(r'(drone-dji:\w+)="([^"]+)"', xmp))
    assert {k: float(v) for k, v in got.items()} == attrs, got
    try:
        with_xmp(out, attrs)
    except AssertionError:
        pass
    else:
        raise AssertionError("a second XMP segment was written")


def test_calibration_sim_pattern_pins_rig_and_lens() -> None:
    """`calibration_sim` on a thinned site (fewer points, two stills a hold): the stepped rotation
    with the box brings back every pod's lens r(theta) within 0.5 px out to 65 deg, the pods' mounts
    relative to each other within 0.02 deg, the common part against the FC's reported frame within
    0.3 deg and the horizontal lever arms within 15 mm, from a start 2 deg, 2 cm and 3% in focal
    length out."""
    from mapping import calibration_sim as cs
    from mapping import rig_calibration as rc

    site = cs.Site(walkway_density=8.0, driveway_density=8.0, ground_density=0.3, radius_m=30.0)
    q, truth = cs.simulate(cs.Pattern(stills_per_hold=2), cs.Noise(), site, seed=1)
    r = cs.score(rc.adjust(q, mode="individual"), truth)
    for p in cs.PODS:
        lens = dict(zip(cs.ANGLES_DEG, r["lens_r_err_px"][p]))
        assert all(abs(lens[a]) < 0.5 for a in cs.ANGLES_DEG if a <= 65), (p, lens)
        assert r["mount_relative_deg"][p] < 0.02, (p, r["mount_relative_deg"])
        assert max(abs(v) for v in r["lever_err_mm"][p][:2]) < 15, (p, r["lever_err_mm"][p])
    assert r["mount_common_vs_fc_frame_deg"] < 0.3, r["mount_common_vs_fc_frame_deg"]


def main() -> None:
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    for t in tests:
        t()
        print("ok", t.__name__)


if __name__ == "__main__":
    main()
