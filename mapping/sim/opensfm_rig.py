"""OpenSfM's rig model for a render: the cameras as one rigid assembly, triggered together.

    python3 -m mapping.sim.opensfm_rig <render_dir> <opensfm_dir>

Writes `rig_cameras.json` (each camera's mount, from the config the render recorded in its
manifest) and `rig_assignments.json` (one rig instance per capture, its images from `geo.txt`)
into an OpenSfM project before it reconstructs. With them, OpenSfM solves one pose per capture
rather than one per image, and the mounts are shared by every capture.

The rig frame is the body frame (FLU) moved to the mean of the camera centres: OpenSfM's GPS prior
on a rig instance is the mean of its images' positions, applied to the instance's origin, so the
origin is put where that prior says it is. A rig camera's pose maps rig-frame points into the
camera frame, as an OpenSfM shot pose maps world points: rotation `R_bc^T` as a rotation vector,
translation `-R_bc^T (t_bc - mean t_bc)`. OpenSfM holds the mounts at these values while a reconstruction has 10
captures or fewer, and past that adjusts them in bundle adjustment against them as priors
(`rig_translation_sd`, `rig_rotation_sd`). The reconstruction's `rig_cameras` records what it ended
with; in a tiles workflow's run that is `opensfm/reconstruction.rig.json`, saved before the rig is
stripped for `export_geocoords`.

Each rig camera is named after its camera (`ne`), never after its OpenSfM camera model: OpenSfM's
global bundle holds fixed any rig camera whose id is a camera model's (`ba_helpers.cc`, `Bundle`),
since that is the identity rig camera it gives each model for shots outside a rig.
"""

from __future__ import annotations

import argparse
import json
import pathlib
from collections import defaultdict

import numpy as np
from scipy.spatial.transform import Rotation

from mapping.sim.rig import rig_from_config


def rig_camera_poses(cams: list, names: set[str]) -> dict:
    """`rig_cameras.json`'s entries: for each camera in `names`, keyed by its name, its pose in the
    rig frame (the body frame moved to the mean of those cameras' centres), as the module docstring
    says."""
    cams = [c for c in cams if c.name in names]
    centroid = np.mean([cam.t_bc for cam in cams], axis=0)
    cameras = {}
    for cam in cams:
        R_cb = cam.R_bc.T
        cameras[cam.name] = {
            "rotation": Rotation.from_matrix(R_cb).as_rotvec().tolist(),
            "translation": (-R_cb @ (cam.t_bc - centroid)).tolist(),
        }
    return cameras


def rig_files(render: pathlib.Path) -> tuple[dict, dict]:
    cfg = json.loads((render / "manifest.json").read_text())["config"]["contents"]
    # Images are <capture>_<camera>.jpg, the capture zero-padded (render.py).
    by_camera = defaultdict(list)
    for line in (render / "geo.txt").read_text().splitlines()[1:]:
        name = line.split()[0]
        capture, camera = pathlib.Path(name).stem.split("_", 1)
        by_camera[camera].append((capture, name))
    cameras = rig_camera_poses(rig_from_config(cfg["rig"]), set(by_camera))
    assignments = defaultdict(list)
    for camera, shots in by_camera.items():
        for capture, name in shots:
            assignments[capture].append([name, camera])
    return cameras, dict(assignments)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("render", type=pathlib.Path)
    ap.add_argument("opensfm", type=pathlib.Path)
    args = ap.parse_args()
    cameras, assignments = rig_files(args.render)
    args.opensfm.mkdir(parents=True, exist_ok=True)
    (args.opensfm / "rig_cameras.json").write_text(json.dumps(cameras, indent=1))
    (args.opensfm / "rig_assignments.json").write_text(json.dumps(assignments, indent=1))
    print(f"{len(cameras)} rig cameras, {len(assignments)} rig instances -> {args.opensfm}")


if __name__ == "__main__":
    main()
