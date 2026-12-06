# Mapping: handoff

For whoever is the mapping agent next. This role covers photogrammetry and data analysis focused
on the world observations: reconstructing the scene from the campod stills, and what those
reconstructions show. Its neighbour is flight-analysis
([`agents/flight-analysis/handoff.md`](../flight-analysis/handoff.md)), which covers the flight
itself: the mechanics of capture, and the behaviour and well-being of the vehicle.

## The charge on this file

Update it at the END of a session, not during. When something here becomes a durable fact it
graduates to a doc (most of this role's go to `analysis/mapping-sim-experiments.md`); when it
becomes work it becomes an issue. What is left is what would otherwise be re-learned by collision.

## The goal

The deliverable, in the operator's words: *"I would like to get stills that look like I used to
get from the DJI, which I could feed to odm. Everything else is downstream of that."* Sharpness and
trackability are the same question: ODM has to reconstruct poses from matched features before
densification matters (`analysis/image-quality-experiments.md`, which flight-analysis keeps).

## What to read, in this order

1. **The previous session.** This role was a session called mapping-savant, 2026-11-04 to
   2026-11-18, before roles existed, and it left no handoff. Its transcript is
   `~/.claude/projects/-home-jovyan-coordinator/014243c7-7a12-47a7-9fab-18fee95f3882.jsonl` on the
   notebook host. It starts from "help me figure out how we'll build maps from images once we
   start capturing good ones", builds the synthetic-capture pipeline, and ends on ODM dense
   reconstruction of the porch area and which reconstruction stacks put the 3D model first. Read
   it, and fill in this handoff from it as this role's first PR.
2. **`analysis/mapping-sim-experiments.md`** -- the ledger: the premise, the runs, the graded
   topics, and the open list.
3. **`analysis/mapping_sim/README.md`** -- the synthetic-capture tool, and what its render does
   not model.
4. **`tiles/tanka/environments/mapping-sim/README.md`** -- the WorkflowTemplate that renders, runs
   ODM and scores on the cluster. Heavy reconstruction runs there, not on the notebook host.
5. **`docs/campod.md`, "Aim geometry"**, with `analysis/campod-coverage.ipynb` -- what the four
   campods see, by camera tilt.
6. **`fables/Datasets/experiments-house-model.md`** (in the fables checkout) -- the form the
   ledgers follow.

## Real flights, and what to take from flight-analysis

- **A still's time on the FC clock** comes from the flight's `derived/time-sync-fc-map.csv`, read
  with `analysis/clock_join.py`'s `load_fc_map` (`AGENTS.md`). Wall-clock labels are near GPS
  time but are not a join key.
- **The vehicle's state at each still** (rates, speed, vibration, motors) is in
  `derived/image-sharpness-vs-motion-<pod>.json`, written by the nightly runner.
- **A new flight** gets the runner (tiles `tanka/environments/flight-analysis/`) as soon as it is
  collected; start from its outputs in the flight's `derived/`.
- **2026-12-05-rotation-canopy** is the first flight flown for camera calibration: a slow stepped
  rotation at about 10 m, then a short one near a wall for targets in the frame corners, which
  limited the previous calibration. Two pods, campod-se and campod-sw. flight-analysis is
  attaching times and frame numbers to its regimes in that flight's notes.
- **Stills carry EXIF** -- the pod, the exposure time, the lens -- from coordinator#717.
- **coordinator#644** (draft, flight-analysis) is a SIFT + RANSAC notebook on consecutive campod
  stills against the FC's motion. The mapping pipeline is ODM, not that notebook.
