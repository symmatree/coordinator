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

## Where the work stands (2026-12-16)

Findings are in `mapping/house-model-experiments.md` (campod topic, map attempt 2 in the log, rolling
shutter topic). What is open:

- **The rig run on map attempt 2 (coordinator#962, its latest comment has the runs).** ODM is now built
  from source on lancer with coordinator's patches (`mapping/odm/patches/`, tiles `odm-build`, 13-19 min;
  image `ghcr.io/symmatree/tiles/odm:main` / `:sha-<coordinator commit>`, labels name what went in). Two
  full runs on the earlier image OOM'd in `reconstruct`; the in-run covariance patch is the likely cause
  and is removed (coordinator#993). A 20-still rig test then hit an OpenSfM bootstrap bug, fixed by
  coordinator#994. Its 20-still test (`runs/flight-2026-12-13-map-attempt-2-legs20-rig-44e093d`) passed
  from a same-capture pair, but in 3 partial reconstructions (12 + two small) where an earlier run made
  one; compare with the full run. **Running: `runs/flight-2026-12-13-map-attempt-2-legs-rig`** (workflow
  `flight-s985k`, image `ghcr.io/symmatree/tiles/odm:sha-44e093d`, 880 legs stills, to `odm_report`).
  Read its `run-record/` when it ends: memory through `reconstruct` without the covariance patch decides
  whether that patch caused the earlier OOMs. Then its free pair on the same stills to the end of OpenSfM.
- **Lens covariance (coordinator#972):** a separate step after `reconstruct` on the saved reconstruction,
  OpenSfM's own bundle setup at zero iterations, points eliminated before inverting. Meets Seth's
  requirement: nothing is re-optimised. Seth's direction: small footprint, perhaps a verb on OpenSfM's
  own command line.
- **Run records:** every mapping workflow ends with `run-record` (coordinator `mapping/run_record.py`,
  `mapping/run-record.ipynb`): the Workflow object, Mimir series and Loki logs as received, rendered, in
  the run's `run-record/<workflow>/`. A kernel OOM's detail is in Loki (`{job="integrations/talos"}`);
  lancer's `dmesg` buffer is flooded by ACPI warnings and holds only minutes.
- **Stills:** `mapping/select-stills.ipynb`'s `mission_items` rule cuts a flight to its survey legs. From
  coordinator#982/#983 the pods capture only on the legs, so new flights need only the quality cuts.
- **ODM build moves to coordinator CI (Seth, 2026-12-16):** coordinator#995 adds `build-odm.yaml`
  (pattern of `build-oak-capture-base`), `mapping/odm/upstream.lock`, `mapping/odm/prepare.sh`; image
  renamed to `ghcr.io/symmatree/coordinator-odm`, with metadata-action's OCI labels plus ODM's license
  (AGPL-3.0-only) and `org.symmatree.*`. After its first push to `main`: check the labels and that the
  package pulls anonymously. tiles#1067 removes the ad hoc lancer build (template, privileged namespace,
  `github-tiles-package-builder` OnePasswordItem, tiles' `build-odm`) and defaults `odm-image` to
  `coordinator-odm:main`. Seth cleans up the 1Password item, revokes the PAT, deletes the `tiles/odm` and
  `tiles/odm-ci` packages; I delete tiles' `build-odm` Actions runs on his word. A hosted runner built it in
  35 min on AMD EPYC 9V45 with AVX-512 (tiles run 49806659439).
- **dotfiles-symm#144:** `role` installs each checkout's pre-commit hook. Until it merges, run
  `pre-commit install` in a new checkout by hand; commit through the hook, never around it.
- **Site frame and formats:** facts `geospatial/frames-and-datums.md` (NATRF2022 via the RTK base,
  ellipsoidal heights, ENU at the base); `docs/flight-data-layout.md` lists the file formats. A 0.5 m
  occupancy grid of the site against flight paths is the next geometry thrust (C++ for the heavy parts,
  OpenVDB out); nothing built yet.
- **RTK base solution:** `facts/geospatial/locations/base_station.md`. About 50 days of base logs are on
  the share (`gps-logs/attic-rtk-base/raw/`); Seth submits to OPUS himself (never send email as him), and
  CSRS-PPP needs his NRCan account. RTKLIB is not installed in the notebook pod.
- **Calibration flight (coordinator#922)**, **camera modules (coordinator#964)**, **open experiments
  (coordinator#966, coordinator#903, house-2 replication)** stand as on 2026-12-14.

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

## How to work (learned 2026-12-14 and 16)

- Before any run: what claim it tests, what result would change a decision, and that the design can show
  it without a confound. Hours-long runs need Seth's yes; any run gets its plan, measured duration and
  place in the sequence said first. Prefer reading existing runs.
- Runs that back a claim use merged code throughout: deployed template, coordinator `main`, an image built
  from merged source. A branch run only when talked over. Never stop or discard a run on my own call.
- Try the real target first, small: a 20-still run of the intended configuration before a full one, not a
  stock or comparison run nobody asked for.
- While a measured run is on lancer, keep my own work off it, and report what ran alongside.
- A merge request is a review request: say what the PR changes, why, the evidence, what was checked and
  what was not.
- Use the tools already built for the DJI work (polisher's `analyze_odm_reconstruction.py` on its
  `symmetry/facts-scripts` branch; the baseline's wall checks; `house_glb.py`) before writing new ones.
- Read the source to answer a code question: ODM 3.6.2 is checked out at `~/odm`, its OpenSfM at
  `~/opensfm-odm`, upstream OpenSfM via `gh api repos/mapillary/OpenSfM`, ArduPilot 4.7.3 at
  `~/ardupilot` (SITL built at 4.7.3; waf needs empy 3.3.4).
- An open point in wanted work is solved or asked about at once, never parked; a requirement Seth has
  stated is tested against, not handed back.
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
