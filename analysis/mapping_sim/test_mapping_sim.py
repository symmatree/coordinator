"""Synthetic tests for mapping_sim. No pytest: `python3 analysis/mapping_sim/test_mapping_sim.py`.

Each pins a way the tool could hand ODM, or the scorer, something confidently wrong: a lens whose
render and recorded intrinsics disagree, a camera pointed somewhere other than its config says, a
truth surface that is not where the pixels put it, a texture that repeats, or a scorer that reports
error where there is none or misses it where there is.
"""

from __future__ import annotations

import copy
import datetime as dt
import hashlib
import pathlib
import tempfile

import numpy as np
import yaml
from scipy.ndimage import gaussian_filter

import manifest
import opensfm_data as od
from lens import KannalaBrandt
from raster import Rasterizer
from render import render
from rig import Pose, attitude_flu_enu, flown, mission, mount_rotation, rig_from_config, rot_z
from score import rodrigues, score
from scene import Box, Scene, box_ring

CONFIG = yaml.safe_load((pathlib.Path(__file__).parent / "configs" / "as-built.yaml").read_text())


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


def test_mount_rotation() -> None:
    down = mount_rotation(0, 90)
    assert np.allclose(down[:, 2], [0, 0, -1])
    fr = mount_rotation(45, 0)
    assert np.allclose(fr[:, 2], [np.sqrt(0.5), -np.sqrt(0.5), 0])  # front-right is -y in FLU
    assert np.allclose(fr[:, 1], [0, 0, -1])  # image down is world down when level
    for a, d, r in ((30, 50, 0), (200, 10, 15), (315, 80, -90)):
        R = mount_rotation(a, d, r)
        assert np.allclose(R.T @ R, np.eye(3)) and np.isclose(np.linalg.det(R), 1)


def test_intersections_land_on_their_surfaces() -> None:
    scene = Scene.from_config(CONFIG["scene"])
    rng = np.random.default_rng(0)
    o = np.column_stack([rng.uniform(-25, 25, 20000), rng.uniform(-25, 25, 20000), np.full(20000, 15.0)])
    d = rng.normal(size=(20000, 3))
    d[:, 2] = -np.abs(d[:, 2]) - 0.3
    d /= np.linalg.norm(d, axis=1, keepdims=True)
    t, idx, _ = scene.intersect(o, d)
    hit = idx >= 0
    assert hit.mean() > 0.99 and (idx[hit] > 0).sum() > 100  # the solids get hit, not just the ground
    p = o[hit] + t[hit, None] * d[hit]
    assert scene.distance(p).max() < 1e-6


def test_straight_down_hits_the_box_top() -> None:
    scene = Scene.from_config({"solids": [{"kind": "plane"}, {"kind": "box", "base": [0, 0, 0], "size": [2, 2, 3], "yaw_deg": 30}]})
    t, idx, n = scene.intersect(np.array([[0.0, 0, 10], [5, 5, 10]]), np.array([[0.0, 0, -1], [0, 0, -1]]))
    assert np.allclose(t, [7, 10]) and list(idx) == [1, 0] and np.allclose(n, [[0, 0, 1], [0, 0, 1]])


def test_many_boxes_cull_to_the_same_answer() -> None:
    # Culling by bounding sphere must not change any hit: compare one shared origin, which culls,
    # against per-ray origins that differ by nothing, which take the general path.
    cfg = {"solids": [{"kind": "plane"}, {"kind": "box_ring", "centre": [0, 0], "radius": 12, "spacing_m": 4, "size": [2, 2, 6]}]}
    scene = Scene.from_config(cfg)
    assert len(scene.solids) == 1 + len(box_ring((0, 0), 12, 4, (2, 2, 6)))
    rng = np.random.default_rng(3)
    d = rng.normal(size=(5000, 3))
    d[:, 2] = -np.abs(d[:, 2])
    o = np.tile([1.0, 2.0, 20.0], (len(d), 1))
    t1, i1, n1 = scene.intersect(o, d)
    o2 = o.copy()
    o2[0, 0] = np.nextafter(o2[0, 0], 2)
    t2, i2, n2 = scene.intersect(o2, d)
    assert (i1 > 0).sum() > 100 and np.array_equal(i1[1:], i2[1:]) and np.allclose(t1[1:], t2[1:])


def test_decal_is_a_star_on_walls_and_roof_only() -> None:
    box = Box(base=(0, 0, 0), size=(10, 8, 6), decals=True)
    fine = np.full(4, 1e-4)
    # Near a wall's centre, either side of a sector edge, the star is black or white.
    a = np.pi / Box.STAR_SECTOR_PAIRS  # one sector width in angle
    wall = np.array([[5.0, 1.5 * np.cos(a * 0.5), 3 + 1.5 * np.sin(a * 0.5)], [5.0, 1.5 * np.cos(a * 1.5), 3 + 1.5 * np.sin(a * 1.5)]])
    roof, bottom = [0.5, 0.5, 6.0], [0.5, 0.5, 0.0]
    v = box.decal(np.vstack([wall, [roof, bottom]]), fine)
    assert sorted(np.round(v[:2])) == [0, 1] and 0 <= v[2] <= 1 and np.isnan(v[3])
    # Off the star (face corner) there is no decal, and too coarse a footprint fades to grey.
    assert np.isnan(box.decal(np.array([[5.0, 3.9, 5.9]]), fine[:1]))[0]
    assert np.isclose(box.decal(wall[:1], np.array([1.0]))[0], 0.5)


def test_texture_does_not_repeat() -> None:
    scene = Scene.from_config(CONFIG["scene"])
    lens = KannalaBrandt(64, 64, 2000.0, 2000.0, 32.0, 32.0)  # narrow: a near-orthographic patch
    cams = rig_from_config({"lenses": {"l": {"width": 64, "height": 64, "focal_px": 2000.0}},
                            "cameras": [{"name": "d", "lens": "l", "azimuth_deg": 0, "depression_deg": 90}]})
    cams[0].lens = lens
    rasterizer = Rasterizer(scene)
    patches = [rasterizer.render(lens, cams[0].R_bc, np.array([x, 0, 10.0])) for x in np.arange(-20, 20, 2.0)]
    # A 0.3 m patch mostly sees a smooth swell of the metre-scale octaves, and any two swells
    # correlate; high-pass first so what is compared is the detail a feature detector would use.
    detail = [(p - gaussian_filter(p, 4.0)).ravel() for p in patches]
    z = [q / np.linalg.norm(q) for q in detail]
    corr = np.array([[a @ b for b in z] for a in z])
    off = corr[~np.eye(len(z), dtype=bool)]
    assert all(p.std() > 0.02 for p in patches)
    assert np.abs(off).max() < 0.6, np.abs(off).max()


def test_triangles_lie_on_their_solids() -> None:
    cfg = {"solids": [{"kind": "plane"}, {"kind": "box", "base": [3, -2, 0], "size": [12, 9, 8], "yaw_deg": 25, "decals": True},
                      {"kind": "cylinder", "x": -5, "y": 4, "radius": 1.5, "z0": 0, "z1": 6}]}
    scene = Scene.from_config(cfg)
    tris, solid = scene.triangles()
    assert len(tris.position) % 3 == 0 and set(solid) == {0, 1, 2}
    for i, s in enumerate(scene.solids):
        assert s.distance(tris.position[solid == i]).max() < 1e-9
    # Stars on the four walls and the roof, each face's radius from its shorter side.
    stars = tris.star_r[solid == 1].reshape(-1, 6)[:, 0]
    assert np.allclose(sorted(stars), [0, 3.6, 3.6, 3.6, 3.6, 4.05])


def _synthetic_reconstruction(truth: dict, s: float, R: np.ndarray, t: np.ndarray) -> dict:
    """What OpenSfM would write if it recovered the truth exactly, in a frame related to the
    scene's by X_rec = s R X_true + t."""
    shots = {}
    for name, sh in truth["shots"].items():
        R_cw = np.array(sh["R_wc"]).T @ R.T
        C = s * R @ np.array(sh["center"]) + t
        ang = np.arccos(np.clip((np.trace(R_cw) - 1) / 2, -1, 1))
        axis = np.array([R_cw[2, 1] - R_cw[1, 2], R_cw[0, 2] - R_cw[2, 0], R_cw[1, 0] - R_cw[0, 1]])
        r = axis / np.linalg.norm(axis) * ang if np.linalg.norm(axis) > 1e-12 else np.zeros(3)
        assert np.allclose(rodrigues(r), R_cw, atol=1e-9)
        shots[name] = {"rotation": r.tolist(), "translation": (-R_cw @ C).tolist(), "camera": "c"}
    pts_true = np.array([[x, y, 0.0] for x in range(-10, 11, 4) for y in range(-10, 11, 4)])
    pts = (s * (R @ pts_true.T)).T + t
    return {"cameras": {}, "shots": shots, "points": {str(i): {"coordinates": p.tolist()} for i, p in enumerate(pts)}}


def test_mission_follows_the_waypoints() -> None:
    # Home, a speed change, then an L: 0.001 deg of latitude north, then east, at 30 m.
    lines = [
        "QGC WPL 110",
        "0\t1\t0\t16\t0\t0\t0\t0\t40.0\t-80.0\t300.0\t1",
        "1\t0\t3\t178\t0\t3\t0\t0\t0\t0\t0\t1",
        "2\t0\t3\t16\t0\t0\t0\t0\t40.0\t-80.0\t30.0\t1",
        "3\t0\t3\t16\t0\t0\t0\t0\t40.001\t-80.0\t30.0\t1",
        "4\t0\t3\t16\t0\t0\t0\t0\t40.001\t-79.999\t30.0\t1",
    ]
    with tempfile.TemporaryDirectory() as tmp:
        path = pathlib.Path(tmp) / "m.waypoints"
        path.write_text("\n".join(lines) + "\n")
        poses = mission({"mission": str(path), "speed_mps": 3, "capture_hz": 1})
    north = np.radians(0.001) * 6378137.0
    east = north * np.cos(np.radians(40.0))
    assert len(poses) == int((north + east) // 3) + 1
    assert np.allclose(poses[0].p_wb, [0, 0, 30]) and np.allclose(poses[1].p_wb, [0, 3, 30])
    assert np.allclose(poses[1].R_wb @ [1, 0, 0], [0, 1, 0])  # nose north on the first leg
    last = poses[-1]
    assert np.allclose(last.R_wb @ [1, 0, 0], [1, 0, 0]) and np.isclose(last.p_wb[1], north)
    assert np.isclose(last.time_s, len(poses) - 1)


def test_ardupilot_attitude_becomes_flu_in_enu() -> None:
    nose, left = [1, 0, 0], [0, 1, 0]
    assert np.allclose(attitude_flu_enu(0, 0, 0) @ nose, [0, 1, 0])  # yaw 0: nose north
    assert np.allclose(attitude_flu_enu(0, 0, 90) @ nose, [1, 0, 0])  # yaw 90: nose east (clockwise)
    assert attitude_flu_enu(0, 10, 0)[2] @ nose > 0  # positive pitch: nose up
    assert attitude_flu_enu(10, 0, 0)[2] @ left > 0  # positive roll: right wing down, left up
    R = attitude_flu_enu(7, -4, 233)
    assert np.allclose(R @ R.T, np.eye(3)) and np.isclose(np.linalg.det(R), 1)


def test_flown_path_reads_the_committed_poses() -> None:
    poses = flown({"poses": "analysis/mapping_sim/configs/flown/2026-10-30-auto.csv"})
    assert len(poses) == 318 and poses[0].time_s == 0 and poses[-1].time_s == 317
    up = np.array([p.p_wb[2] for p in poses])
    assert 20 < up.min() and up.max() < 32
    tilt = np.degrees(np.arccos([p.R_wb[2, 2] for p in poses]))
    assert tilt.max() < 30  # the crash at the end of the log is cut off


def test_manifest_records_the_config_and_every_file() -> None:
    config_path = pathlib.Path(__file__).parent / "configs" / "as-built.yaml"
    with tempfile.TemporaryDirectory() as d:
        out = pathlib.Path(d)
        started = dt.datetime.now(dt.timezone.utc)
        truth = render(CONFIG, out, scale=1 / 64, limit=2)
        m = manifest.write(out, config_path, CONFIG, truth, ["render.py"], started, dt.datetime.now(dt.timezone.utc))
        on_disk = sorted(str(p.relative_to(out)) for p in out.rglob("*") if p.is_file())
        assert on_disk == sorted([*m["files"], "manifest.json", "README.md"])
        assert m["files"]["geo.txt"] == hashlib.sha256((out / "geo.txt").read_bytes()).hexdigest()
        assert m["config"]["path"] == "analysis/mapping_sim/configs/as-built.yaml" and m["config"]["contents"] == CONFIG
        assert len(m["software"]["commit"]) == 40 and m["images"]["count"] == 8
        assert m["software"]["commit"] in (out / "README.md").read_text()


def test_solid_labels_follow_the_scene() -> None:
    for path in (pathlib.Path(__file__).parent / "configs").glob("*.yaml"):
        cfg = yaml.safe_load(path.read_text())["scene"]
        assert len(od.solid_labels(cfg)) == len(Scene.from_config(cfg).solids), path.name


def test_feature_truth_lands_where_the_pixel_projects_back() -> None:
    cfg = yaml.safe_load((pathlib.Path(__file__).parent / "configs" / "map-test-mission.yaml").read_text())
    scene = Scene.from_config(cfg["scene"])
    cam = rig_from_config(cfg["rig"])[0]
    pose = Pose(time_s=0.0, p_wb=np.array([30.4, -45.0, 30.0]), R_wb=rot_z(np.radians(90)))
    R_wc = pose.R_wb @ cam.R_bc
    C = pose.p_wb + pose.R_wb @ cam.t_bc
    # OpenSfM's normalised coordinates of pixel centres across the frame.
    size = max(cam.lens.width, cam.lens.height)
    uv = np.stack(np.meshgrid(np.arange(8, cam.lens.width, 401) + 0.5, np.arange(8, cam.lens.height, 257) + 0.5), -1).reshape(-1, 2)
    norm = np.stack([(uv[:, 0] - cam.lens.width / 2) / size, (uv[:, 1] - cam.lens.height / 2) / size], 1)
    assert np.allclose(od.to_pixels(norm, cam.lens.width, cam.lens.height), uv)
    ft = od.feature_truth(scene, cam.lens, R_wc, C, uv)
    hit = ft["solid"] >= 0
    assert hit.all()
    assert np.allclose(scene.distance(ft["point"]), 0, atol=1e-6)
    back, front = od.project(cam.lens, R_wc, C, ft["point"])
    assert front.all() and np.allclose(back, uv, atol=1e-6)
    assert np.allclose(np.linalg.norm(ft["point"] - C, axis=1), ft["range"])


def test_score_exact_reconstruction_is_zero_error() -> None:
    with tempfile.TemporaryDirectory() as d:
        truth = render(CONFIG, pathlib.Path(d), scale=1 / 64, limit=3)
    R = mount_rotation(17, 33, 5)
    rec = _synthetic_reconstruction(truth, 0.7, R, np.array([100.0, -40, 3]))
    rep = score(truth, [rec, {"shots": {}}])
    assert rep["images"]["reconstructed"] == rep["images"]["total"] == 12
    assert abs(rep["alignment"]["scale"] - 1 / 0.7) < 1e-9
    assert rep["position_error_m"]["max"] < 1e-9
    assert rep["rotation_error_deg"]["max"] < 1e-6
    assert rep["point_to_surface_m"]["max"] < 1e-9
    assert rep["reconstructions"] == [12, 0]


def test_score_sees_a_bad_shot_and_a_missing_one() -> None:
    with tempfile.TemporaryDirectory() as d:
        truth = render(CONFIG, pathlib.Path(d), scale=1 / 64, limit=3)
    rec = _synthetic_reconstruction(truth, 1.0, np.eye(3), np.zeros(3))
    names = sorted(rec["shots"])
    del rec["shots"][names[0]]
    bad = copy.deepcopy(rec["shots"][names[5]])
    R_cw = rodrigues(np.array(bad["rotation"]))
    C = -R_cw.T @ np.array(bad["translation"]) + [0.5, 0, 0]
    bad["translation"] = (-R_cw @ C).tolist()
    rec["shots"][names[5]] = bad
    rep = score(truth, [rec])
    assert rep["images"]["missing"] == [names[0]]
    assert rep["images"]["reconstructed"] == 11
    assert 0.3 < rep["position_error_m"]["max"] < 0.6  # the similarity fit spreads a little of it


def _calibration_problem(seed: int = 1, noise_px: float = 0.5):
    """Three cameras on a vehicle that climbs and turns in steps over uneven ground, seeing a lens
    between equidistant and stereographic; observations with Gaussian noise. -> (Problem, true lenses)."""
    import lens_calibration as lc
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
    import lens_calibration as lc

    p, truth = _calibration_problem()
    fit = lc.adjust(p, mode="pooled", n_k=4, max_nfev=200)
    det = lc.determination(p, fit)
    reach = np.degrees(np.percentile(fit.theta, 99))
    deg = np.linspace(5, reach, 12)
    for c in range(3):
        err = lc.radius_px(fit.lenses[c], deg) - lc.radius_px(truth[c], deg)
        sd = lc.radius_sd_px(p, fit, det, c, deg)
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
    import lens_calibration as lc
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
    fit = lc.adjust(p, mode="individual", n_k=4, max_nfev=100)
    det = lc.determination(p, fit)
    i = det.names.index("cam2 k4")
    assert np.isnan(det.sd[i]), (det.sd[i], det.weak)
    assert np.isfinite(det.sd[det.names.index("cam0 fx")])


def main() -> None:
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    for t in tests:
        t()
        print("ok", t.__name__)


if __name__ == "__main__":
    main()
