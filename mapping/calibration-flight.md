# Calibration flight

A flight flown to calibrate rekon10's campods, and how it is processed. The pattern and the analysis
are one design: the flight is flown so that the analysis can separate the quantities below, and both
change as each try shows what they miss. coordinator#922 is the issue for it; the rules for choosing
stills are in [`select-stills.ipynb`](select-stills.ipynb), and where calibration fits into mapping
runs is in [`README.md`](README.md), "Calibration and mapping".

## The claim

From photogrammetry on a calibration flight flown for it, we can recover:

1. **each camera module's lens model** (focal length, principal point, distortion), across the whole
   frame, corners included;
2. **the cameras' mounts relative to each other**: rotations and positions;
3. **the cameras relative to the FC**: where the camera group sits against the FC's position
   reference.

The calibration uses only stills taken with the vehicle stationary, in rotation and in translation
(Seth, 2026-12-19). A calibration flight can stop for every still, as a mapping flight cannot, so a
still's motion during its readout and exposure moves nothing in it.

Below, each part has the theory of what determines it, the evidence so far, and the next test. The
claim stands when each part comes out of a flight with an uncertainty small enough to use as a prior
for mapping runs, and agrees with an independent check where one exists (a tape measure between
the cameras, a second flight).

## The pattern

Flown at the walkway and driveway, at a height of about 3 m:

1. **Take off from the walkway.**
2. **Stepped rotation, in Auto, over the junction of the walkway and the driveway.**
   `ardupilot/stepped-rotation.waypoints` ([`ardupilot/missions.md`](../ardupilot/missions.md)): 36
   steps of 10 deg with a 6 s hold after each, about 217 s in SITL. It uses the position and height
   where Auto is entered.
3. **A box, flown by hand, with the heading held fixed,** stopping at each corner and about halfway
   along each side. Each side covers different ground.
4. **Optionally, a second stepped rotation**, at the junction or at the box's far corner.
5. **Land on the walkway.**

**The site, from 2026-12-13-map-attempt-2's orthophoto** (`runs/flight-2026-12-13-map-attempt-2-legs-rig`,
measured by eye, about +-1 m; east and north in metres from that flight's takeoff point, its `POS` at
liftoff, 40.5324627, -80.0420002):

- the junction of walkway and driveway is at about (-7, +11), about 40.53256, -80.04208;
- the walkway runs about 27 m from the junction south-east to the house corner;
- the driveway runs a straight-ish 30 m south from the junction, then curves east to the garage
  apron; north of the junction it continues under the trees.

## Processing

In order, with what each step produces. Runs go on lancer through the tiles `mapping` workflows.

1. **Collect and run the flight-analysis runner** ([`docs/post-flight-collection.md`](../docs/post-flight-collection.md),
   [`analysis/runner.py`](../analysis/runner.py)): the flight's `derived/`, including
   `time-sync-fc-map.csv` (each still on FC time) and `image-sharpness-vs-motion-<pod>.json`.
2. **Choose the stills** with [`select-stills.ipynb`](select-stills.ipynb): stationary, with body
   rate and speed near zero over each still's readout and settled before it; takeoff and landing out.
   A list per phase (the rotation, the box's stops) and one for the whole flight.
3. **A free run**: the tiles `flight` workflow with `rig=no`, to the end of OpenSfM. Each still's pose
   is solved independently, with its own GPS prior.
4. **A rig run**: the same with `rig=yes`, mounts from [`rigs/rekon10.yaml`](rigs/rekon10.yaml)
   under OpenSfM's rig priors.
5. **Judge the solves:**
   - [`reconstruction-review.ipynb`](reconstruction-review.ipynb): residuals, badly placed points,
     what each still holds on.
   - [`rig-extrinsics.ipynb`](rig-extrinsics.ipynb) on the free run: each pod's mount against the
     FC's attitude per still, its spread, a lag scan, pod-to-pod rotations per capture, lever arms
     against the FC's `POS`. Writes `rig.yaml`.
   - [`rig-calibration.ipynb`](rig-calibration.ipynb): `rig_calibration.py`'s fit of one mount per pod
     and a correction to the FC's pose at each capture, against ODM's solution and the free fit.
     Writes `rig.yaml`.
   - [`lens-calibration.ipynb`](lens-calibration.ipynb): each lens refitted with the poses and points,
     what the data determined, and where on the sensor and at what angle the observations stop.
   - [`height-sources.ipynb`](height-sources.ipynb): solved heights against the EKF, RTK GPS, baro and
     the rangefinder.
6. **Propose** new values for [`rigs/`](rigs/) and [`lenses/`](lenses/) as a PR, with the evidence;
   a notebook's output is not taken as a prior mechanically ([`README.md`](README.md)).

## Theory: what determines each quantity

### The lens

Every observation is a point at a known angle off the camera's axis landing at a pixel, so the lens
model is pinned wherever observations of well-placed points fall. It is pinned only where they
fall: the fit cannot see the lens beyond the observations' reach.

**Where the frame looks.** With the free run's solved poses and ODM's lens (f 2095 px,
`runs/flight-2026-12-13-map-attempt-2-legs-free-44e093d`), the cameras look about 70 deg below the
horizon:

| part of the frame | off axis | below horizontal | ground at height h |
|---|---|---|---|
| centre | 0 | 70-73 deg | 0.35h ahead |
| top edge, middle | 34 deg | 35-39 deg | 1.4h |
| sides, middle | 60-62 deg | 25-29 deg | 1.9-2.1h |
| bottom corners | 71 deg | 27-29 deg | about 1.9h, behind and to the side |
| top corners | 69-70 deg | 8-11 deg | 5-7h |

The corner angles come from ODM's lens, which is what is in doubt past 60 deg.

**What a rotation does.** A point at elevation e below the camera sits about 70 - |e| deg off axis
when the camera faces it and about 110 - |e| deg when it is behind and to the side, so a yaw rotation
carries it across a band of the lens, not only around it. One hover over a long feature carries each
point from the inner lens toward the outer, in all four pods. The top corners need ground at 5-7 times
the height: 15-21 m at 3 m, which the walkway and the driveway each reach from the junction.

**Points need 3D positions.** Each pod sits about 11 cm off the yaw axis, so in a rotation each camera
moves on a circle: a point 25 m away shifts about 0.25 deg (about 9 px) over a revolution. The box's
stops give the baselines that place points.

**ODM drops the outer lens.** OpenSfM rejects observations with large residuals, and the outer lens
carries the most error from distortion, rolling shutter and angle. The outer zone can be measured in
two stages: pin poses and points with the inner lens, then search for those fixed points in the outer
zone of other stills and use each find as a direct measurement of the mapping from angle to pixel.

### The cameras relative to each other

**Rotations** are pinned by every capture: each pod pair's relative rotation per capture involves
neither the FC nor the world frame. A rotation common to all pods is not: against the FC it trades
with the FC's yaw, and inside OpenSfM's rig it trades with every capture's orientation, held only by
`rig_rotation_sd`.

**Positions** are pinned by parallax across the 20 cm between pods. At 30 m that is about 0.4 deg; at
3 m, about 4 deg. Close range is what makes these observable from images. A tape measure between the
cameras is an independent check, and a constraint if the flight cannot pin them.

### The cameras relative to the FC

**Position.** With the vehicle stationary, the camera group's horizontal offset from the FC's
position reference is fixed by heading: in a rotation it traces a circle around the FC's position,
which the solved camera positions measure against GPS. The box's stops spread the positions in two
directions, which pins the solve's frame (a solve whose positions lie on one line is free to tilt
about it) and gives the baselines.

On survey legs flown nose-first, with no ground control, a shift of the camera group along the
body's forward axis is nearly free in the rig: the GPS prior holds only each capture's origin, and the
solve can trade the group's offset against the whole reconstruction sliding along track. The
stationary rotation is what fixes it against the FC.

**In OpenSfM's rig model**, each capture's GPS prior goes on the rig instance's origin, at the
average of its stills' GPS positions (`ba_helpers.cc`, the rig instance position priors in all three
bundles); the per-pod offsets in the priors are averaged away. The group's offset from the GPS is then
held only by `rig_translation_sd`. In the free solve each still has its own prior at the receiver's
accuracy, so there the offsets come from the priors, not from the images.

**Height** against the FC's sources is [`height-sources.ipynb`](height-sources.ipynb)'s; the
rangefinder pins it to centimetres in a hover (2026-12-06).

### Motion during a still

The sensor reads out over 68.1 ms, top row first. By arithmetic, what motion left in a "stationary"
still does:

- **translation:** v x 68.1 ms of travel during readout; at range d that is about 143 v / d px, so
  0.05 m/s is about 2.4 px at 3 m;
- **rotation:** about 2.4 px per deg/s of body rate.

At 3 m translation matters about ten times as much as at 30 m, so the selection's speed limit sets
how far the stationary stills are from still. Wind is what holds the vehicle off zero: on
2026-12-13-autocal's hovers the airborne stills' median body rate was 2.0 deg/s and median speed
0.07 m/s (coordinator#922). ODM's `--rolling-shutter` corrects only the translation term, from each
still's velocity (`opensfm/actions/rs_correct.py`); it is for mapping flights.

## Evidence and next test

### The pattern on synthetic observations

[`calibration_sim.py`](calibration_sim.py) projects ground points laid out as the site (the walkway
and driveway as dense strips from the junction, sparser ground to 40 m) through `rigs/rekon10.yaml`'s
mounts and `lenses/`'s lenses from the poses a pattern flies, with wind wander of the true pose (5 cm,
1 deg), an FC attitude bias of 0.2 / 0.2 / 2 deg plus noise per capture, RTK position noise (2 cm, 3 cm
vertical) and 0.5 px pixel noise, and fits it with `rig_calibration.adjust` from a start 2 deg, 2 cm
and 3% in focal length out. It tests our solver, not OpenSfM's. Eight seeds per pattern, at
coordinator `fbfcbbb`; the reports are `mapping-sim/calibration-sim/2026-12-19-fbfcbbb/` on the
datasets share. p90 over the seeds, worst pod:

| pattern | captures | common rotation, against the FC's frame | pod to pod | lever arm, horizontal | lens r(theta) at 40 / 60 / 70 deg | observations at 65-70 deg, per pod |
|---|---|---|---|---|---|---|
| A: rotation at the junction and the box, 3 m, 4 stills a hold | 176 | 0.05 deg | 0.002 deg | 5 mm | 0.09 / 0.09 / 0.10 px | about 6,000 |
| B: the rotation alone | 144 | 2.2 deg | 0.002 deg | 4 mm | 0.12 / 0.13 / 0.17 px | about 5,000 |
| C: the box alone, fixed heading | 32 | 0.13 deg | 0.004 deg | 69 mm | 0.29 / 0.25 / 0.16 px | about 1,200 |
| D: A with a second rotation at the box's far corner | 320 | 0.04 deg | 0.001 deg | 5 mm | 0.09 / 0.07 / 0.06 px | about 15,000 |
| E: A at 10 m | 176 | 0.09 deg | 0.001 deg | 7 mm | 0.06 / 0.06 / 0.06 px | about 11,000 |
| F: A with one still a hold | 44 | 0.10 deg | 0.004 deg | 7 mm | 0.20 / 0.20 / 0.20 px | about 1,400 |

- **Each half of the pattern carries one quantity.** Without the box, a rotation of everything about
  the vertical is held only weakly (B), as in coordinator#922's synthetic hover; without the rotation,
  the horizontal lever arms are not pinned (C).
- **The common rotation is the FC's.** Against the true mounts every pattern is off by the FC's
  attitude bias (0.4-3.6 deg on these seeds); against the mounts as the FC reports the body, A
  is within 0.05 deg. Mounts are relative to the body as the FC reports it.
- **Several stills a hold** halve the lens and lever-arm errors of one (F against A); a second
  rotation (D) adds lens observations and little else.
- **What it does not model:** every point is detected and matched, with no outliers; the ground is
  flat; the true lens is the fitted model; the lever arms' vertical part is held to its start by
  `rig_calibration` (a yaw rotation cannot separate it from an FC height bias). These are best cases
  for the geometry.

### 1. Lens models

- **Evidence.** 2026-12-06-four-no-cap's rotation over the walkway at about 12 m (`lens-calibration-rotation/`
  in its run): pooled f 2029 px against ODM's 2105-2110, a 3.6% disagreement in scale from 30 to 70
  deg, unresolved; reach p99 65-66 deg, limited by a 20 px gate against ODM's lens and by few
  observations out there. ODM's self-calibrated lenses across runs: f 2091-2110 px; k1/k2 about
  0.073/-0.043 on 2026-12-06 and 0.086-0.098/-0.072 to -0.087 on the 2026-12-13 runs, not separated
  into a real change at a remount and focal length trading with distortion. 2026-12-13-autocal was not
  fitted: its solve is tilted 24 deg (coordinator#922).
- **Sharpness at low height.** Stills held still at 1-3 m by the rangefinder are as sharp as at 8-13 m
  or sharper on 2026-12-06, 2026-12-13-autocal and 2026-12-13-map-attempt-2 (median sharpness from
  `derived/image-sharpness-vs-motion-<pod>.json`; unconfirmed but possible, from ad hoc analysis). The
  metric mixes focus with ground detail per pixel.
- **Synthetic.** Pattern A recovers every pod's r(theta) within 0.1 px out to 70 deg, with about
  6,000 observations per pod at 65-70 deg, when every point is matched (above).
- **Next test.** The flight above; `lens-calibration.ipynb` on its rotation stills, reporting reach
  per pod. Not built: the outer-zone search described under the theory.

### 2. Mounts relative to each other

- **Evidence, rotations.** Each pod pair's relative rotation per capture is within a median 0.08-0.11
  deg of its mean on map attempt 2's free run (`rig-extrinsics/` in
  `runs/flight-2026-12-13-map-attempt-2-legs-free-44e093d`), 0.12-0.14 deg on 2026-12-06's rotation,
  and 0.04 deg for se against sw on 2026-12-13-autocal. Holding the pods rigid costs 0.06 px of
  reprojection error on matching inputs: 1.368 px free and 1.428 px in the rig, both with
  `--rolling-shutter` (`runs/flight-2026-12-13-map-attempt-2-legs-free-rs-94da275`,
  `-legs-rig-rs-94da275`), against about 3.7 px that 0.1 deg of real flex between pods would move a
  pixel. Most of the free run's pod-to-pod scatter is therefore the free solve's own freedom.
- **Evidence, positions.** On map attempt 2's legs at about 30 m, with mounts free under 0.1 m
  (`runs/flight-2026-12-13-map-attempt-2-legs-rig-27d4bd9`), the camera centres moved 7-13 cm from
  the model: the front pair 4-7 cm lower and the rear pair 5-6 cm higher than their priors, and every pod 4-11 cm
  behind its prior along track, on every leg. The pods are fixed about 20 cm apart, so this is not their
  geometry. With `--rolling-shutter` and the same freedom
  (`runs/flight-2026-12-13-map-attempt-2-legs-rig-rs-94da275`), reprojection error fell from 1.53 to
  1.43 px and the mounts' rotations moved 0.05-0.09 deg instead of 0.53-0.61, but the centres still
  moved 7-10 cm, mostly together, and every pod sits 6-10 cm behind its prior along track on every leg
  (per leg, 6-11 cm). The translation term of rolling shutter, as ODM corrects it, is not what holds
  them there. In the rig the GPS prior holds only each capture's origin and the group's offset from it
  only `rig_translation_sd`, and with no ground control these nose-first legs do not pin that offset:
  the 6-10 cm is where the solve came to rest, not a measurement of the mounts. The stationary
  calibration (part 3) measures it.
- **Synthetic.** Pattern A recovers the pods' mounts relative to each other within 0.002 deg and the
  horizontal lever arms within 5 mm (above).
- **Next test.** The flight's rotation and box at 3 m; a tape measure between the cameras.

### 3. The cameras relative to the FC

- **Evidence.** In a synthetic hover, `rig_calibration.py` pins the mounts relative to each other and
  the horizontal lever arms but holds a rotation of all mounts about the vertical only to 0.74 deg; a
  lateral leg of 10 m brings it to 0.05 deg (`test_mapping.py`, two seeds; table in coordinator#922). A
  solve whose positions lie on one line is free to tilt about it: 2026-12-13-autocal's two hovers 5 m
  apart left its solve tilted 24 deg. On map attempt 2's survey legs, with the mounts free in the rig,
  the camera group sits 6-10 cm behind its GPS priors along track on every leg, with and without
  rolling-shutter correction (part 2). On map attempt 2's free run the mounts against the FC's 25 Hz
  attitude scatter a median 0.37-0.39 deg per still, best lag 0.00 s at a 0.02 s step.
- **Synthetic.** The rotation and the box together pin the common rotation against the FC's frame to
  0.05 deg and the horizontal lever arms to 5 mm; the rotation alone leaves the common rotation at
  2.2 deg, the box alone the lever arms at 69 mm (above).
- **Next test.** `rig-calibration.ipynb` on the flight's stationary stills: the mounts and lever arms
  against the FC's pose, with the rangefinder's height. On renders through ODM (`mapping/sim`), pattern
  A and pattern B: what OpenSfM's own rig recovers when the answer is known, and whether a pattern
  known to be weak shows as a failure. After the flight, map attempt 2's legs again with the
  calibrated mounts as the rig prior and a tight `rig_translation_sd`.
