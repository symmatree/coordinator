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

## Where the work stands (2026-12-22)

Findings are in `mapping/house-model-experiments.md` (campod topic, rolling shutter topic, the
`min_num_features` theory), `mapping/calibration-flight.md` and `mapping/sim/experiments.md` (topic 9).
Nothing is running. What is open:

- **Map attempt 2, the runs to compare** (`runs/flight-2026-12-13-map-attempt-2-legs-*`, 880 legs stills,
  coordinator#962): free; free with `--rolling-shutter` (`-rs-94da275`); the rig with mounts held fixed
  (`-legs-rig`, before coordinator#998 the mounts could not move); the rig with mounts free under 0.1 m,
  without and with rolling-shutter correction (`-rig-27d4bd9`, `-rig-rs-94da275`); and the half-size
  feature twins (`-free-fqhigh-94da275`, `-free-rs-fqhigh-94da275`). Rolling-shutter correction lowered
  error in free and rig alike (free 1.401 -> 1.368 px, rig 1.527 -> 1.428). Holding the pods rigid costs
  0.06 px on matching inputs. In the rig the camera group slides 6-10 cm behind its GPS priors along
  track: OpenSfM puts one GPS prior on each capture's origin and holds the mounts' offsets only by
  `rig_translation_sd`, so nose-first legs without ground control do not pin it. Not timing: the stills
  are PPS-placed (Seth).
- **Resolution (2026-12-21):** half-size features cost 16-23% in angular reprojection error on real
  stills but no pose precision (pod-pair rotation scatter per capture, about a robust centre); the
  half-size corrected run misplaced 7 captures at the last leg's end. In the sim the two sizes were equal
  and 30,000 features beat 10,000 by about 30% (topic 9). Not yet written up: the real-stills result,
  and the error budget step by step (feature localisation, motion during readout, lens model, extrinsics,
  priors, products) in the docs' form -- situation, belief, direct test -- with "how to get a better
  input" kept separate (Seth). `rig-extrinsics.ipynb` takes its spread about the mean rotation, which a
  few grossly wrong stills distort; the robust figures above were ad hoc.
- **Calibration flight (`mapping/calibration-flight.md`, coordinator#922):** stationary stills only; the
  stepped rotation now leaves collection on (coordinator#1011) so the hand-flown box is captured.
  `mapping/calibration_sim.py` (results `mapping-sim/calibration-sim/2026-12-19-fbfcbbb/`): rotation plus
  box pins lens, mounts and horizontal lever arms; the rotation alone leaves a common rotation about
  the vertical, the box alone the lever arms. Seth flies a box with sides forward/back and sideways at a
  fixed heading, not a diamond; the sim's box is a diamond (corners (0,0), (8,-8), (0,-16), (-8,-8) m) and
  should be changed to what he flies. Level 2 (renders through ODM) agreed: pattern A and pattern B
  (rotation only), not yet set up. The sim has no lens error beyond its fitted model; adding one is a gap.
- **2026-12-19-calibration** (the runner's analysis, flight-analysis): se and nw collected, 896 stills
  each; sw flew but is not collected; ne did not fly. No `pps.log` in the pod bundles, so
  `derived/time-sync-fc-map.csv` maps only the coordinator and the stills cannot be placed yet. RTK fixed
  until about FC 757 s, then float. To be reflown.
- **Blackfly (docs/blackfly.md, docs/rekon10/flir-blackfly-s.md):** Seth plans to trigger it from the PPS
  and put the campods' middle row on the PPS edge. coordinator#1018 is the viewer idea (projector screens,
  fused bowl, walked in time or space).
- **ODM image:** built on lancer by tiles `odm-build` (`ghcr.io/symmatree/tiles/odm:sha-<coordinator
  commit>`); `sha-94da275` has OpenSfM patches 0001-0003. coordinator#995 (the build in coordinator CI)
  and tiles#1067 are open. The 56Gi ODM limit stopped `ultra` with 30,000 features on the 1,272-image
  render; Seth may raise lancer's memory split to about 100 GB, which needs `odmResources` raised too.
- **Lens covariance (coordinator#972)**, **run records**, **site frame**, **RTK base solution**,
  **camera modules (coordinator#964)**, **open experiments (coordinator#966, coordinator#903)** stand as on
  2026-12-16.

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

## How to work (learned 2026-12-14 to 22)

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
- Frame a question as the docs do: the situation, the belief, the direct test (a better or a worse
  input, say); how to get that input is a separate list, and none of it waits on a future flight.
- Wait loops: `pgrep -f` matches its own command line; watch a PID or the workflow phase instead.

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
