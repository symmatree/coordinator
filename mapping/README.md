# mapping/

Building maps and models from what the cameras saw: campod flights, the earlier DJI imagery, and
synthetic captures with a known answer ([`sim/`](sim/)). One body of code serves all three, so the
sim exercises the same reconstruction and calibration code a flight does.

**Read first:** [`house-model-experiments.md`](house-model-experiments.md) -- what is understood,
and what is not, about the mechanisms of capture and processing, the levels of success that scope
the work, and the method. [`sim/experiments.md`](sim/experiments.md) is the same for what synthetic
captures show.

| file | what |
|---|---|
| [`lens.py`](lens.py) | Kannala-Brandt fisheye, which is OpenCV's fisheye model and OpenSfM's `fisheye_opencv`, so recovered intrinsics compare directly with rendered or fitted ones. |
| [`opensfm_data.py`](opensfm_data.py) | readers for what OpenSfM writes before reconstruction: features, matches, the binary `tracks.csv`, and pixel conversion. |
| [`lens_calibration.py`](lens_calibration.py) | an OpenSfM reconstruction -> every camera's focal length, principal point and k1..k4, refitted with every pose and point by Levenberg-Marquardt with the points eliminated (Schur complement); distortion pooled or per camera. Reports what the data determined from the information matrix reduced to the lens, naming any direction it cannot see. |
| [`lens-calibration.ipynb`](lens-calibration.ipynb) | that fit over every camera a reconstruction has, from more than one starting shape: where on each sensor and at what angle the observations lie and where they stop, residual by angle, r(theta) with its 2-sigma band and the span beyond the observations' reach shaded, the spread between starts, which lens directions the data determined, and the nearest shape on the equidistant-stereographic family. Parameterized by `opensfm_dir`; emits `lens-calibration.json` (including the fit in OpenSfM camera format) and figures into `lens-calibration/` beside it. |
| [`flight_priors.py`](flight_priors.py) | a flight's campod stills -> ODM `geo.txt` and `priors.json`: each still placed between two of the FC's `CAM` rows (one per PPS edge) through the flight's `derived/time-sync-fc-map.csv`, the FC's own position and attitude at those edges interpolated to the exposure, and the camera's offset from the FC origin through that attitude. The camera offsets come from the rig model in `sim/configs/as-built.yaml`. |
| [`lenses/`](lenses/) | best-known intrinsics per camera module, one file each, in OpenSfM's `fisheye_opencv` form (what ODM's `--cameras` takes). Modules are interim-labelled by the corner they were on in the 2026-12-13 flights until they are physically labelled; a module's intrinsics follow the module, not the corner (mounts are in `rigs/`). |
| [`odm/patches/`](odm/patches/) | patches the tiles `odm-build` workflow builds ODM with. `odm/` is applied with `git apply` to the ODM checkout before its Dockerfile runs, in name order; `opensfm/`, when it holds any, is copied to its `SuperBuild/cmake/opensfm-patches/`, where ODM's build applies them to OpenSfM. `odm/0001-requirements-six`: ODM 3.6.2's `opendm/photo.py` imports `six`, which its `requirements.txt` does not list; python-dateutil 4.0.0 no longer brings it in. `odm/0002-opensfm-patch-hook`: OpenSfM's `PATCH_COMMAND` runs `apply-opensfm-patches.sh`, which applies any `opensfm-patches/*.patch` (a script, since CMake splits a command line at `;`), as ODM applies `ceres.patch` to Ceres. `odm/0003-cpu-target-znver4`: the Dockerfile takes ODM's portable path, whose `gcc`/`g++` wrappers replace any `-march` with `znver4` (lancer, coordinator#971). `odm/0004-opensfm-config-from-project`: a project's own `opensfm-config.yaml`, if present, is appended to the OpenSfM `config.yaml` ODM writes, last, so its settings override ODM's (PyYAML keeps a repeated key's last value); ODM has no option for settings such as `rig_translation_sd`. `odm/0005-ceres-from-github`: the SuperBuild fetches Ceres 2.0.0 from its GitHub release archive with the archive's SHA-256, not from `ceres-solver.org`, which by 2027-01-01 answered with an unrelated web page. `odm/0006-cameras-arg-not-mutated`: `get_opensfm_camera_models` adds its `*_prior` keys to a copy of each `--cameras` entry, not to the entry itself; ODM saved the edited entries to `options.json`, so the next ODM run in the same project saw `--cameras` as changed and reran from `dataset`, which in the rig flow (two ODM runs) deleted the rig files. `opensfm/0001-bundle-shot-poses-instance-cameras`: `BundleShotPoses` adds the camera of every shot in the rig instances it adjusts, not only of the shots being adjusted, as upstream OpenSfM's `CollectShotPosesIds` does; without it, a rig reconstruction whose initial pair is two pods of one capture fails at bootstrap with "Camera ... doesn't exist". `opensfm/0002-rig-statistics-loop-variable`: upstream OpenSfM's `d1165f9d52`; `stats.rig_statistics` tested a stale loop variable and raised `KeyError` on a rig camera not named after a camera model, which ended ODM in `compute_statistics`. `opensfm/0003-rs-correct-rig-shot-pose-copy`: `rs_correct` (ODM's `--rolling-shutter`) moves a copy of each shot's pose, not the shot's own; a shot in a rig instance has an immutable pose, and setting it raised "Cannot set an immutable pose". |
| [`flight_rig.py`](flight_rig.py) | OpenSfM's rig model for a flight run: `rig_cameras.json` and `rig_assignments.json` in its `opensfm/`, one rig instance per capture (frame number), each pod a rig camera named by its pod (`ne`), mounts from a rig config (default [`rigs/rekon10.yaml`](rigs/rekon10.yaml)). Flight runs use the rig with OpenSfM's loose rig priors by default (Seth, 2026-12-14). |
| [`rigs/rekon10.yaml`](rigs/rekon10.yaml) | rekon10's campod mounts as read from 2026-12-13-map-attempt-2's free solve on its survey legs (`rig-extrinsics.ipynb`), with the model's positions. |
| [`height-sources.ipynb`](height-sources.ipynb) | a flight run's solved camera heights, moved to the FC origin with the priors' lever arms, against the FC's height sources at each still's FC time: the EKF at the PPS edges (what the priors used) and at 25 Hz, RTK-fixed GPS, baro, and the tilt-corrected rangefinder. Per source and per phase, the spread left after one offset, and the time lag that minimizes it. Parameterized by `run_dir` and `flight_dir`; emits `height-sources.json` and figures into `height-sources/` beside the run. |
| [`rig_calibration.py`](rig_calibration.py) | an OpenSfM reconstruction of a flight -> the pods' mounts on the FC body (rotation and lever arm, in `sim/rig.py`'s frame), fitted in one bundle adjustment with a correction to the FC's pose at each capture (held by per-axis priors), the lens and the points, on `lens_calibration`'s solver. The FC's pose is `XKF1`'s attitude and `POS`'s position at each still's FC time, with the height optionally from RTK-fixed GPS or the rangefinder. A pure hover pins the pods' mounts relative to each other and the lever arms, but not a rotation of all of them about the vertical; a lateral leg does (`test_mapping.py`). |
| [`rig-calibration.ipynb`](rig-calibration.ipynb) | a flight run's stills in one window, solved three ways on the same observations -- ODM's solution, `lens_calibration`'s free fit, `rig_calibration`'s rig fit -- with residuals and pose-parameter counts, poses against ODM's after one rotation and offset for the whole solution, pod-to-pod rotations, the rig and the fitted corrections to the FC's pose, and residual by capture. Emits `rig.yaml` and `rig-calibration.json` into `rig-calibration/` beside the run. |
| [`rig-extrinsics.ipynb`](rig-extrinsics.ipynb) | a free-floating flight run (no rig constraint) -> each pod's mount relative to the FC body as the FC reports it, over a window of FC time: azimuth, depression and roll in `sim/rig.py`'s convention, their spread per still against the EKF attitude at 25 Hz and at the PPS edges, with a lag scan; each pod pair's relative rotation per capture, which involves neither the FC nor the world frame, against a second run's; lever arms in the body frame. Emits `rig.yaml` (the model rig with the measured mount angles) and `rig-extrinsics.json` into `rig-extrinsics/` beside the run. |
| [`run_record.py`](run_record.py) | a cluster workflow -> what the services recorded of it, stored as received: the Argo Workflow object, Mimir `query_range` responses (CPU, memory, disk and network per pod, and every pod on the same nodes) and Loki log responses per pod. Run by the tiles `mapping` workflows' exit handler into the run's `run-record/<workflow>/`, or by hand while Mimir and Loki still hold the window. |
| [`run-record.ipynb`](run-record.ipynb) | a `run_record.py` capture -> the workflow's steps; ODM's stages and the commands within them, timed by their log lines, with each one's peak memory and CPU; CPU and memory over time against request and limit; and every other pod on the nodes over the window. Reads only the capture; emits `run-record.json` and `figures/` beside it. |
| [`calibration_sim.py`](calibration_sim.py) | a calibration pattern on synthetic observations: ground points laid out as the walkway/driveway site, projected through the rig and lenses from the poses the pattern flies with wind, FC and pixel noise, fitted by `rig_calibration.adjust` over many seeds. Reports each mount's error (absolute, common against the FC's frame, pod to pod), the lever arms, each lens's r(theta) and the observations per band of angle. No images: it tests our solver, not OpenSfM's. |
| [`calibration-flight.md`](calibration-flight.md) | the calibration flight: what it is claimed to recover (lenses, mounts, the cameras against the FC), the pattern flown, the processing and what each tool produces, the theory of what determines each quantity, and the evidence and next test for each. |
| [`test_mapping.py`](test_mapping.py) | tests for the lens model and the lens fit (a known lens recovered within its error bars; a direction the data cannot see reported as such), run by `test.sh`. |

## Calibration and mapping (Seth, 2026-12-14)

There is no separate offline solve. ODM, through OpenSfM's bundle adjustment, is the one driver: each
flight's run solves the camera positions, the rig and the lenses together, with priors on the rig
(`rigs/`) and on each camera module's lens (`lenses/`). The prior's strength is set per run
(OpenSfM's `rig_translation_sd`, `rig_rotation_sd`, `exif_focal_sd`, `principal_point_sd`,
`radial_distortion_k*_sd`): loose where the flight's data determines a quantity, tight where it does
not. Flight runs use the rig, under its loose priors, by default.

There are still calibration flights. For a new camera module or mount configuration, a calibration
mission ([`calibration-flight.md`](calibration-flight.md), coordinator#922) is flown and run
the same way; its solve sets that configuration's rig prior and each module's lens prior, checked
against the module's earlier intrinsics where there are any. Mapping flights then start from those
priors and do not need easily tracked targets to stay calibrated.

The notebooks (`lens-calibration.ipynb`, `rig-calibration.ipynb`, `reconstruction-review.ipynb`)
judge a solve -- what the data determined, how it compares with ODM, the FC and GPS -- and are not a
second stage of it. A new best-known rig or lens is not taken from a notebook mechanically: it is
proposed as a PR to `rigs/` or `lenses/` with its justification, and Seth and the mapping role decide
it together; that is why they are checked-in state. Intrinsics follow the camera module, mounts
follow the corner. With the rig under loose priors, the solve still has the freedom to show a mount
that moves (a flapping belt, a slipped mount) as the solved extrinsics pulling away from the prior.

The rig is itself a model refinement: fewer parameters, closer to the physical truth. Further ones
come the same way, one at a time as they earn their parameters, into the same solve rather than as
separate stages: the FC's attitude as an orientation prior, and the FC's trajectory with slowly
varying corrections in place of a pose per capture (coordinator#962).

## Running

Run from the repo root; the code is the `mapping` package (`python3 -m mapping.flight_priors ...`,
`python3 -m mapping.sim.render ...`), and the notebooks import it the same way. ODM and anything
of its size run on the cluster: the `tiles` `mapping` WorkflowTemplates
(`tanka/environments/mapping/`), on lancer. On the NAS `datasets` share, renders and runs are kept
under `mapping-sim/` as before; each run's `run.json` says what it was made from.

## ODM, patched and built from source (Seth, 2026-12-14)

ODM does the work, with better parameterization and reporting than it has stock. That is the path
between writing our own solver and living with ODM's limitations, or OpenSfM's: what ODM and
OpenSfM already do well stays theirs, and where the model or the output falls short, a small
change to their source closes the gap.

- **Parameterization.** Fewer, more physical parameters in the same solve: the rig in place of a
  free pose per still, then the FC's attitude as an orientation prior and its trajectory in place
  of per-capture poses (coordinator#962). Most of this is already OpenSfM's model and config; a
  patch adds what its `reconstruct` does not feed.
- **Reporting.** What the solve determined, from the solve itself: first the lens intrinsics'
  covariance (coordinator#972), which OpenSfM computes for no camera today.
- **The build.** Patches to OpenSfM are applied inside ODM's own build, as ODM applies its patch to
  Ceres (`PATCH_COMMAND` in `SuperBuild/cmake/`), and the image is built with ODM's own Dockerfile.
  To that build code it looks stock. There is no second build pass over the published image: these
  projects' deployment is often crufty, and this combines two of them. The same build targets lancer's hardware, an AMD CPU
  and GPU, rather than the generic target the published image uses (coordinator#971).
