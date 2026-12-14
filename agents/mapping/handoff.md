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

## Where the work stands (2026-12-14)

Findings are in `mapping/house-model-experiments.md` (campod topic, map attempt 2 in the log, rolling
shutter topic). What is open:

- **Map attempt 2** (`runs/flight-2026-12-13-map-attempt-2`) is the first physically plausible map of the
  yard: 1,444/1,444 stills, displacement median 0.06 m. Weak spots seen: the van's rear, the greenhouse
  corner (thin in the sparse solve too, not bending poses). Not yet looked at: the textured model's walls,
  and the wall-plane checks (method in the min40 baseline README; to become a notebook, verified first
  against the DJI baseline's 1.5/3.1/8.5/17 cm). Ground control is Seth's, about a week out.
- **Rig mode by default (Seth's ruling):** coordinator#963 (`flight_rig.py`, `rigs/rekon10.yaml`, mounts from
  map attempt 2's rig fit) then tiles#1049 (draft until #963 merges). Next run, for Seth's yes: map attempt
  2 in rig mode on corrected priors, against its free solve.
- **Priors (coordinator#958, draft):** pose at mid-readout from `POS`/`XKF1`; `CAM` rows only for the time
  map (they read the AHRS 0-20 ms after the pulse, median 10 ms); speed written as XMP for ODM's
  rolling-shutter correction (translation only; zero velocity for our stills without it, coordinator#903).
- **Bundle adjustment:** use OpenSfM's own C++ adjuster through ODM, not a bespoke solver (coordinator#962):
  rig priors loose, a light patch to feed FC attitude and emit lens covariances; FC attitude and trajectory
  are later refinements in the same solve. coordinator#961 (analytic Jacobians) is the Python reference.
  coordinator#965 records the calibration model: one solve per flight, calibration flights set priors,
  new best-known values go in by PR decided with Seth.
- **Camera modules:** interim-labelled by corner; intrinsics per module in `mapping/lenses/` (coordinator#964);
  flight-platform asked to name each corner's module in flight notes.
- **Calibration flight (coordinator#922):** the dry run (2026-12-13-autocal, ne/nw capped) solved 24 deg
  tilted east-west (a one-direction leg leaves rotation about it free); next: a box, two sides crabbing.
- **Open experiments:** seeded ODM runs with synthetic tracks (coordinator#966); the centre-time pose
  prediction (coordinator#903: positions inconclusive under tight priors; orientation lag scan next);
  replicate house-2 to measure run spread (Conclusion 1's caveat, coordinator#947 merged).
- **Other open PRs:** coordinator#918 (rig-extrinsics notebook), #959 (map attempt 2, usable, rolling shutter).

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

## How to work (learned 2026-12-14)

- Before any run: what claim it tests, what result would change a decision, and that the design can show
  it without a confound. Hours-long runs need Seth's yes. Prefer reading existing runs.
- Use the tools already built for the DJI work (polisher's `analyze_odm_reconstruction.py` on its
  `symmetry/facts-scripts` branch; the baseline's wall checks; `house_glb.py`) before writing new ones.
- Read the source to answer a code question: ODM 3.6.2 is checked out at `~/odm`, its OpenSfM at
  `~/opensfm-odm`, ArduPilot 4.7.3 at `~/ardupilot` (SITL built at 4.7.3; waf needs empy 3.3.4).
- An open point in wanted work is solved or asked about at once, never parked.
- Use flight names, not workflow IDs.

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
