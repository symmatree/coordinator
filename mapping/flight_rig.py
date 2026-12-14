"""OpenSfM's rig model for a flight run: each capture's campod stills as one rig instance.

    python3 -m mapping.flight_rig <flight dir> <run dir> [--rig mapping/rigs/rekon10.yaml]

Writes `rig_cameras.json` and `rig_assignments.json` into `<run dir>/opensfm/` before ODM runs, as
`mapping/sim/opensfm_rig.py` does for a render, in the same rig frame and conventions (that module's
docstring). The stills are those `<run dir>/geo.txt` names (`flight_priors.py` writes it); a capture
is a frame number (`campod-<pod>_<frame>_...jpg`), shared by the pods' stills of one PPS second;
each pod is one rig camera, named after the OpenSfM camera model its stills get (from a still's
EXIF, found under `<flight dir>/captures/`). The mounts come from `--rig`, a rig config whose
cameras are named by pod.

OpenSfM then solves one pose per capture, holding the mounts to these values under its rig priors
(`rig_translation_sd`, `rig_rotation_sd`). Seth's ruling (2026-12-14): flight runs use the rig with
those loose priors by default; a free solve is the occasional check.
"""

from __future__ import annotations

import argparse
import json
import pathlib
from collections import defaultdict

import yaml

from mapping.sim.opensfm_rig import opensfm_camera_id, rig_camera_poses
from mapping.sim.rig import rig_from_config


def rig_files(flight: pathlib.Path, stills: list[str], rig: dict) -> tuple[dict, dict]:
    by_pod = defaultdict(list)
    for name in stills:
        pod = name.split("_")[0]                     # campod-ne
        by_pod[pod].append((int(name.split("_")[1]), name))
    ids = {}
    for pod, shots in by_pod.items():
        still = next((flight / "captures" / pod).glob(f"*/{shots[0][1]}"))
        ids[pod.split("-", 1)[1]] = opensfm_camera_id(still)
    assert len(set(ids.values())) == len(ids), f"pods share an OpenSfM camera model: {ids}"
    missing = sorted(set(ids) - {c["name"] for c in rig["cameras"]})
    assert not missing, f"no mount in the rig config for {missing}"
    cameras = rig_camera_poses(rig_from_config(rig), ids)
    assignments = defaultdict(list)
    for pod, shots in by_pod.items():
        for frame, name in shots:
            assignments[f"{frame:08d}"].append([name, ids[pod.split("-", 1)[1]]])
    return cameras, dict(assignments)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("flight", type=pathlib.Path)
    ap.add_argument("run", type=pathlib.Path)
    ap.add_argument("--rig", type=pathlib.Path, default=pathlib.Path(__file__).parent / "rigs" / "rekon10.yaml")
    a = ap.parse_args()
    stills = [line.split()[0] for line in (a.run / "geo.txt").read_text().splitlines()[1:] if line.strip()]
    cameras, assignments = rig_files(a.flight, stills, yaml.safe_load(a.rig.read_text())["rig"])
    out = a.run / "opensfm"
    out.mkdir(parents=True, exist_ok=True)
    (out / "rig_cameras.json").write_text(json.dumps(cameras, indent=1))
    (out / "rig_assignments.json").write_text(json.dumps(assignments, indent=1))
    sizes = sorted({len(v) for v in assignments.values()})
    print(f"{len(cameras)} rig cameras, {len(assignments)} rig instances (stills per instance: {sizes}) -> {out}")


if __name__ == "__main__":
    main()
