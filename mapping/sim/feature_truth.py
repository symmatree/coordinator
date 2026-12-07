"""What each feature of a render truly looked at.

`feature_truth` casts each feature's ray through the rendered camera into the scene, so every
feature has the surface point, the solid and the range it truly saw; `solid_labels` names the
solids the way a person would (ground, house, house star, tree ring at r m). The OpenSfM readers
these work with are `mapping/opensfm_data.py`.
"""

from __future__ import annotations

import numpy as np

from mapping.lens import KannalaBrandt
from mapping.sim.scene import Box, Scene, box_ring


def solid_labels(scene_cfg: dict) -> list[str]:
    """One label per solid in `Scene.from_config` order."""
    out = []
    for s in scene_cfg["solids"]:
        kind = s["kind"]
        if kind == "box_ring":
            ring = box_ring(**{k: v for k, v in s.items() if k != "kind"})
            out += [f"tree r={s['radius']:g}"] * len(ring)
        elif kind == "box" and s.get("decals"):
            out.append("house")
        else:
            out.append({"plane": "ground"}.get(kind, kind))
    return out


def feature_truth(scene: Scene, lens: KannalaBrandt, R_wc: np.ndarray, centre: np.ndarray, uv: np.ndarray) -> dict[str, np.ndarray]:
    """Cast the rays through pixel coordinates `uv` from one rendered camera.

    -> `point` (world, NaN where the ray meets nothing), `solid` (index, -1 for sky), `range` (m),
    `footprint` (m across one pixel at the hit, along the surface), `star` (on a Siemens star)."""
    rays, theta = lens.unproject(uv)
    d = rays @ R_wc.T
    o = np.broadcast_to(centre, d.shape)
    t, idx, n = scene.intersect(o, d)
    hit = idx >= 0
    point = np.full(d.shape, np.nan)
    point[hit] = centre + t[hit, None] * d[hit]
    rng = np.where(hit, t, np.nan)
    cos_inc = np.abs(np.einsum("ij,ij->i", n, d))
    footprint = np.where(hit, t * lens.pixel_angle(theta) / np.maximum(cos_inc, 0.05), np.nan)
    star = np.zeros(len(uv), dtype=bool)
    for i in np.unique(idx[hit]):
        s = scene.solids[i]
        if isinstance(s, Box) and s.decals:
            m = idx == i
            star[m] = ~np.isnan(s.decal(point[m], footprint[m]))
    return {"point": point, "solid": idx, "range": rng, "footprint": footprint, "star": star}
