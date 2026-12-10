# Mapping: handoff

For whoever is the mapping agent next. This role works on using the data the vehicle captures:
the stills, and the maps and models built from them. Its neighbour is flight-analysis
([`agents/flight-analysis/handoff.md`](../flight-analysis/handoff.md)), which works on the vehicle
and the flight. The line between the two is not sharp and is not to be drawn: work follows the
conversation, and either role reads the other's notebooks when a question needs them.

## The charge on this file

Update it at the END of a session, not during. When something here becomes a durable fact it
graduates to a doc; when it becomes work it becomes an issue. What is left is what would otherwise
be re-learned by collision. It points at docs; it does not restate them.

## Read first

**[`mapping/house-model-experiments.md`](../../mapping/house-model-experiments.md), all of it.**
It is the record of what is understood, and what is not, about how capture and processing work. It
sets the scope of the exercise (its levels of success) and the method for the whole of it. This
file does not summarize it.

## How to work

- These are slow, complex operations being debugged. Use repeatable outputs, and the standard
  analyses where a tool already exists (the flight-analysis runner's notebooks for a flight, the
  `mapping-sim` workflows for ODM); an analysis worth repeating becomes code in the repo.
- Frame questions and conclusions in careful, traceable, limited terms: what was observed, in
  which run, by which method. "X caused Y" is a large claim and usually wrong.
- The evidence is on the datasets share: flights under `flights/` (layout in
  [`docs/flight-data-layout.md`](../../docs/flight-data-layout.md)), DJI imagesets under
  `imagesets/bond_ave/`, map runs under `mapping-sim/runs/`. A run is cited where it is evidence for
  or against a theory in the experiments doc, not listed for its own sake.
- ODM runs start from the settled settings (tiles `tanka/environments/mapping/README.md`, "Settled
  ODM settings"), read from the experiments docs, never from ODM's defaults or first principles.
  Presets may differ later; none starts over.

## Results on earlier settings

The sim runs that `mapping/sim/experiments.md` cites were run before those settings, mostly on
ODM's defaults; each one's `README.md` on the share says which. Uncited sim runs were deleted
(2026-12-10). Consider replicating the cited ones on the settled settings. Seth expects that
changing settings or tools will come to mean reprocessing much of what is on the share, more or
less automatically; that is not designed yet.

## Three sources of imagery

DJI Mini 3 Pro imagery and logs (2026-02), the rekon10 campods, and synthetic captures. Each shows
something different about the pipeline: its practical state today, and its theoretical limits.
All three go through the same code, [`mapping/`](../../mapping/README.md); synthetic captures and
what they test are in [`mapping/sim/experiments.md`](../../mapping/sim/experiments.md), with the
renderer in [`mapping/sim/`](../../mapping/sim/README.md). The cluster workflows are tiles
`tanka/environments/mapping/`.

## Reconstruction stacks other than ODM

Seth is considering them and has talked through how that would work. For now one is a check on ODM,
or a second look when ODM gives puzzling results; moving off ODM wholesale is an option. Hardware is
not a reason to rule a tool out: say what it needs and what it might buy, and Seth decides.

## Lancer

Everything this role runs goes on lancer. The other nodes have 3-4 GB of RAM free and their own
work to do. The session's own notebook pod is on lancer too, so a heavy job competes with it for
memory. Ask Seth for the runs a
piece of work needs, sized and sequenced against that.

## Where the work stands (2026-12-08)

What has been found is in the experiments doc, "First campod reconstruction". What is in flight:

- **On lancer:** `flight-lmq4v` (namespace `mapping`), the masked rotation-only run into
  `mapping-sim/runs/flight-2026-12-06-four-no-cap-rotation-under-10`. One run at a time: the
  whole-flight masked run through to ODM's report goes in after it (`flight` template with
  `stills` empty, `masks=inputs/masks/2026-12-06-four-no-cap`, `--end-with odm_report` in `odm-args`).
- **coordinator#911 (draft):** `mapping/reconstruction-review.ipynb`, layers 1 and 2. Layer 3 and the
  re-triangulation test go on that branch.
- **Seth's next asks, in order given:** compare the two runs; the map from the whole flight; layer 3;
  the extrinsics extraction as a notebook section (it was a one-off script); re-gate the lens fit.

How the selection and masks work: a run takes a list of stills and a mask directory; the choosing is
in `mapping/select-stills.ipynb` and `mapping/vehicle_mask.py`, not in the template (Seth: the run
must not become a union of every selection rule used). Missions: `ardupilot/missions.md`.

## How Seth wants the analysis framed

- **Say what a comparison measures and what it cannot.** A residual is defined against a solution; an
  "observation" is one feature in one still; a figure binned by a derived quantity (a projected angle)
  can show artefacts of the binning.
- **Results without a checked-in source** go in as "unconfirmed but possible, from ad hoc analysis";
  anything meant as evidence is code in the repo run on the share.
- **Trade-offs on more than one axis.** For a selection, say what each option keeps (coverage,
  observations, ties), not one count, and do not ask for a number on one axis.
- **Read the code or the docs before simulating**, and the repo's docs before calling a behaviour
  news (the FC clock's rate is in `docs/flight-data-interpretation.md`).

## Real flights, and what to take from flight-analysis

- **A still's time on the FC clock** comes from the flight's `derived/time-sync-fc-map.csv`, read
  with `analysis/clock_join.py`'s `load_fc_map` (`AGENTS.md`). Wall-clock labels are near GPS
  time but are not a join key.
- **The vehicle's state at each still** (rates, speed, vibration, motors) is in
  `derived/image-sharpness-vs-motion-<pod>.json`, written by the nightly runner.
- **A new flight** gets the flight-analysis runner (`analysis/runner.py`) as soon as it is
  collected; start from its outputs in the flight's `derived/`.
- **2026-12-05-rotation-canopy** is the first flight flown for camera calibration: a slow stepped
  rotation at about 10 m, then a short one near a wall for targets in the frame corners, which
  limited the previous calibration. Two pods, campod-se and campod-sw. flight-analysis is
  attaching times and frame numbers to its regimes in that flight's notes.
- **Stills carry EXIF** -- the pod, the exposure time, the lens -- from coordinator#717.
- **coordinator#644** (draft, flight-analysis) is a SIFT + RANSAC notebook on consecutive campod
  stills against the FC's motion. The mapping pipeline is ODM, not that notebook.
