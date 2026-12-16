# analysis/

Flight-log and VIO analysis for the rekon10 platform. Building maps from the cameras -- the lens
fit, flight priors, the sim, and the house-model experiments -- is [`../mapping/`](../mapping/).

**Before trusting a number out of any of this:** which clock to use, how a sortie appears in a log,
and what each stream is and is not good for are in
[`docs/flight-data-interpretation.md`](../docs/flight-data-interpretation.md). Several entries there
exist because a notebook or a script here got it wrong first.

| file | what |
|------|------|
| [`flight-analysis.ipynb`](flight-analysis.ipynb) | the per-flight FC-log notebook: sortie timeline, modes and arm events, GPS, vibration, ESC, attitude and EKF summaries, compass, and the telemetry links over the armed window (coordinator#229): the FC's per-channel `MAV.txp` against the frames in the paired coordinator session's `vehicle.tlog` and the ground tlogs, with each tlog's sequence-number loss and per-message-type rate and gaps. The pairing and the armed window in UTC come from `derived/time-sync.json`. Writes the agent-readable `manifest.json` the other notebooks consume. Parameterized by `input_file` (the `.bin`) and `flight_dir`. Run by the flight-analysis runner (below). |
| [`time-sync.ipynb`](time-sync.ipynb) | every clock pairing on the vehicle for one flight, each against the figure `docs/time-base.md` advertises: the FC's drift against GPS and against the pulse (`CAM` edges), with its rate in 60 s windows; each machine's clock steps and when it was steady on the pulse, from chrony's collectd series (current error, selected source, missed polls) and journal events, with `pps.log` phase from then; `timesync.jsonl` and `fc_time.jsonl` (the FC against the coordinator's PPS-disciplined clock, two routes, boot epochs from the fits); still sidecars and `frames.jsonl` pod against pod, and camera sync over the session -- the offset each client measured per leader packet, the correction it requested, and the shutters on a common axis; and the closure -- each UTC label against GPS, first to last. Every DS3234 write `coord-rtc` made, from the coordinator's `journal.log`. Pairs each `.bin` to a coordinator session and FC boot by boot epoch rather than assuming one per session. Builds the reference map from each machine's wall time to FC time through the PPS edges (`clock_join.py`), written to `derived/time-sync-fc-map.csv`, with each session's pairing misses, the FC interval against the machine's between steady edges, and a check against the GPS-label route. Parameterized by `flight_dir`; emits `derived/time-sync.json`, `derived/time-sync-fc-map.csv` and figures. |
| [`tlog_read.py`](tlog_read.py) | read a MAVLink tlog (8-byte BE microsecond stamp, then the frame) as a frame table: dispatches on content not suffix, slices a long file by byte offset before decoding, decodes only headers so unknown ids still count, steps over and counts junk bytes. `seq_loss` per sender from the 8-bit sequence numbers; `message_table` per type with rate and gap stats. CLI: `python3 analysis/tlog_read.py <tlog> [--t0 --t1]`. |
| [`ardupilot_log.py`](ardupilot_log.py) | canonical `parse_log()` + ArduPilot message-type constants. Imported by the notebooks. |
| [`feat_stream.py`](feat_stream.py) | decode a `.feat` estimator-input fixture: IMU/feature datagrams, **frame-loss accounting** against the device timestamp grid (E31, [#156](https://github.com/symmatree/coordinator/issues/156)), intrinsics recovered from the stream, stereo triangulation and depth stats (E32). CLI: `python3 analysis/feat_stream.py <fixture>`. |
| [`clock_join.py`](clock_join.py) | a machine's wall time to FC time through the PPS edges both sides logged (`CAM` rows against `pps.log`): edges identified once per run of consecutive pulses by majority vote under a coarse map, pods through the coordinator's edges, the `timesync.jsonl` fit standing in where a log has no `CAM` rows. `time-sync.ipynb` builds the map; `load_fc_map` is how other notebooks read it. Tests: `python3 analysis/test_clock_join.py`. |
| [`capture_align.py`](capture_align.py) | put capture data on the FC clock: detect and **repair the boot-time NTP wall-clock step**, fit coordinator-wall -> FC time from `VISP.RTimeUS` (no GPS arithmetic), and derive the airborne window physically (E30). |
| [`still_banding.py`](still_banding.py) | horizontal blur banding in rolling-shutter stills, OAK-D or campod. **The row-sharpness model is `row_sharpness`: the 95th percentile of local gradient magnitude across each row, blown-out pixels excluded -- not var-of-Laplacian or any row mean**, for reasons the module docstring gives. `frame_bands` fits it on one frame; `score_still` summarises a still for a session sweep. Also the older scene-cancelled two-frame method (E34). Reports the periodogram and rejects peaks at the search bound. CLI: `python3 analysis/still_banding.py <session-dir>`. |
| [`image-sharpness-vs-motion.ipynb`](image-sharpness-vs-motion.ipynb) | every still scored with `still_banding`, placed on the FC clock (campod by `exposure_wall_ns` through `derived/time-sync-fc-map.csv`; OAK-D by gyro cross-correlation) and set against angular rate, EKF speed, `VIBE` and each motor's rev rate, including whether the fitted band frequency follows any motor frame by frame. Parameterized by `flight_dir`, `captures_dir`, `fc_bin`, `campod`; emits `image-sharpness-vs-motion-<camera>.json` and figures. |
| [`local_pose.py`](local_pose.py) | Step A -- frame-to-frame relative pose direct from the tracker features, VINS out of the loop; rotation from bearings, translation from depth-scaled RANSAC, integration that never bridges a dropped-frame gap (E35). |
| [`vibration-spectrogram.ipynb`](vibration-spectrogram.ipynb) | vibration spectrum over time for **every accelerometer on the vehicle** -- FC raw `ACC` plus whichever ADXL345s the campods carried (zero, one or two per pod; where each sat is in the flight's README) -- on one shared FC time axis, with the per-motor rev and blade-pass lines overlaid from ESC RPM. Places every ADXL345 sample on the FC clock from its own batch stamp by its own `clk` records (boot -> wall) and `derived/time-sync-fc-map.csv` (wall -> FC), reports the pod clock against its PPS edges, and runs every spectral estimate on hole-free runs interpolated onto a uniform grid -- the parts' emitted rates are only sanity-checked against nominal, never used for a frequency. Reports amplitude ratios between mounting points. Parameterized by the FC `.bin`, plus `captures_dir` and `campod` -- one pod per run, so a flight with two instrumented pods runs it twice; emits `vibration-spectrogram-<pod>.{png,json}`. |
| [`link-map.ipynb`](link-map.ipynb) | every link and positioning quality figure the vehicle and ground recorded, placed on the EKF track (`POS`) as switchable map layers: GPS fix/sats/HDop and `GPA` accuracy, the F9P's `UBX1` interference view, the ELRS receiver's uplink LQ / RSSI (radio 1) / SNR from `RAD`, the ELRS MAVLink channel's packet rates, the coordinator's wlan0 counters from collectd, and the ground backpack's packet counts; for mLRS, the receiver's RADIO_STATUS from `RAD` (split from the ELRS rows), the mLRS MAVLink channel's packet rates, and from `ground/mlrs-*.tlog` the attic Ranger's RADIO_STATUS and the downlink frames lost at the ground. The mLRS RSSI against range and bearing from the station (`mlrs_station`), as plots and per-range and per-sector tables. Says which link figures are not recorded at all. Presents, does not grade. Parameterized by `input_file` (the `.bin`); emits `derived/link-map-<log>.{html,png,json}` and `link-map-<log>-mlrs-range.png`. |
| [`power-sensors.ipynb`](power-sensors.ipynb) | what the pack delivered, from the PM02D (`BAT` 0), against the commanded throttle (`CTUN.ThO`, `RCOU`): current, voltage and power over the flight, energy and charge over the armed span, hover power, the battery's rest voltage and internal resistance from its sag under load, and power against throttle as a fitted power law; the FC's analog shunt (`BAT` 1) against the PM02D on 1 s means, with the `BATT2_AMP_PERVLT` it implies. ESC telemetry, which is not usable on this vehicle, is in an appendix only. Parameterized by `input_file` (the `.bin`) and `flight_dir`; emits `derived/power-sensors-<log>.{json,png}`. Run by the flight-analysis runner (below). |
| [`wind-response.ipynb`](wind-response.ipynb) | how the vehicle held position against wind in airborne Loiter, along the control chain: the EKF against RTK GPS (position at the CG through `GPS1_POS`, velocity and its lag); the push it leaned against, from the lean-implied acceleration (`PSCN`/`PSCE` `AN`/`AE`) split into a steady part and gusts, against the velocity loop's integrator; the hold's position, velocity and altitude errors and each hands-off excursion with its time to peak and to recover; the velocity PID's terms; how closely lean, attitude and rate followed what was asked (lag and error per stage, rate error split at 5 Hz); throttle and each motor's command against the mixer's floor and ceiling, with the rate loop's `LIMIT` flag; and each stick input, with whether it pointed back toward the hold point. A heading section bins the hold by which side of the airframe faced the wind (relative to the nose, body-frame components), over a window set by `heading_t0`/`heading_t1` -- a yaw sweep, for the airframe's side-to-side differences. No wind speed: `EK3_DRAG_BCOEF` is 0, so the EKF estimates none. Parameterized by `input_file` (the `.bin`); emits `derived/wind-response-<log>.{json,png}`. Run by hand after the runner; not in the nightly set. |
| [`vehicle-health.ipynb`](vehicle-health.ipynb) | every self-report on the vehicle for one flight, in one place: the FC's `PM`, `MCU`, `POWR`, `STAK`, `DSF`, per-port `UART`, per-channel `MAV`, `UBX1`/`UBX2`, `GRXH`/`GRXS`, `TSYN`, `ERR`/`EV`/`MSG`; and per machine session, collectd (CPU, memory, temperature, disk, interfaces, per-process), the throttle logger, and the journal lines that mention failure, restart, oom or throttling. No thresholds or verdicts -- it is the baseline later flights are compared against. Parameterized by `flight_dir`; emits `derived/vehicle-health.json` and figures. |
| [`vehicle_health.py`](vehicle_health.py) | the readers both of those use: collectd CSVs, `journal.log`, `coord-throttle-log` lines, FC `TimeUS` -> UTC from `GPS`, counter-to-rate with reset handling, and `RAD` decoded per the ELRS receiver source. Tests: `python3 analysis/test_vehicle_health.py`. |
| [`image-quality-experiments.md`](image-quality-experiments.md) | experiment ledger for **image quality** -- sharpness, banding, focus, blur -- graded in the form of the house-model doc, with dead theories kept struck through rather than deleted. Keeps the **OAK-D and the campod as separate instruments**: different sensor, readout, mount, and vibration field, so a result from one is not a result about the airframe. |
| [`pose_calibration.py`](pose_calibration.py) | per-axis scale and bias from held poses, and the rotation between two accelerometers on one body. Selects a **contiguous span per held orientation** and takes the window from its **centre**, because a first-satisfying-window search lands where the transient is still decaying. Reports how many poses are **independent** rather than how many there are, and says so when the fit has no spare degrees of freedom. CLI: `python3 analysis/pose_calibration.py <capture-dir> --json out.json`. |
| [`test_pose_calibration.py`](test_pose_calibration.py) | synthetic tests for it. Each pins a way the answer can be confidently wrong -- a cross-axis error vanishing into a diagonal fit, a window taken from a span's leading edge, a held-but-noisier pose being rejected, and a rotation residual that cannot see a sensor moved about its own axis. |
| [`ringdown.py`](ringdown.py) | bump-test analysis: find each tap, fit its decay per candidate band, and report **frequency and damping** per tap so the scatter across taps is the error bar. Refuses to fit a record that is not impulses-in-silence -- run on a steady fan it would otherwise return that fan's shaft harmonics as a table of modes. `compare_arms` pairs two nominally identical arms. CLI: `python3 analysis/ringdown.py <accel-*.jsonl> [<other-arm.jsonl>]`. |
| [`ringdown.ipynb`](ringdown.ipynb) | runs `ringdown.py` over one time window of one `campod-accel` capture and shows what it found -- impulses located, bands searched, modes that survived, three figures, and a `ringdown.json` summary beside the capture. Takes the window as a parameter because a capture normally holds startup, handling and pose changes too, all of which are impulses. Makes no argument about any particular airframe; that goes in the theory docs. |
| [`test_analysis_modules.py`](test_analysis_modules.py) | synthetic-fixture tests for the four modules above. No NAS, no hardware, no pytest: `python3 analysis/test_analysis_modules.py`. |
| [`test_ringdown.py`](test_ringdown.py) | synthetic tests for `ringdown.py`, same style: `python3 analysis/test_ringdown.py`. Each pins a way the fit can be confidently wrong -- damping biased low by fitting into the noise floor, a mode invented out of an empty band's filter transient, a steady source fitted as a modal table. |
| [`vio-input-alignment.ipynb`](vio-input-alignment.ipynb) | aligns a `vio-ipc-record` fixture to the FC `.bin` by motion cross-correlation, compares OAK-D IMU vs FC IMU, and asks whether the camera IMU sees motor vibration (coordinator [#42](https://github.com/symmatree/coordinator/issues/42)). Run manually; not part of the nightly cron. |
| [`vio_ekf_compare.py`](vio_ekf_compare.py) | vetted comparison lib: load VINS pose + FC EKF, time-align by angular-rate cross-correlation, Umeyama scale/rotation, ATE over the usable window. Imported by `vio-quality.ipynb`. |
| [`estimator-input-audit.ipynb`](estimator-input-audit.ipynb) | **input-side** audit for one flight, parameterized by the FC `.bin`: clock tie and airborne window, frame loss, feature supply and scene depth, local relative pose, still banding, contact sheet. Wires up the four modules above and emits `estimator-input-audit.json` alongside the input. Regenerates E30-E32, E34, E35. |
| [`vio-quality.ipynb`](vio-quality.ipynb) | per-flight comparison of the **deterministically regenerated** VINS pose (`*.vinspose.csv` from `vio-offline-runner`, with a provenance sidecar) against FC EKF/GPS truth. Parameterized by `input_file` (the `.bin`); **consumes** flight-analysis's `manifest.json` for FC facts rather than re-deriving them; emits `vio-quality.json`. Runs *after* flight-analysis. |
| [`campod-coverage.ipynb`](campod-coverage.ipynb) | what the four campods see, swept over camera tilt: how many cameras see each ground point, and how many resolve it at a given GSD on the ground and on the camera-facing side of a trunk at chosen heights. Lenses are each pod's ODM self-calibration averaged over `run_dirs`; azimuths and positions from a `mapping_sim` config. Parameterized by `run_dirs`, `config`, `depressions_deg`, `height_m`, `gsd_m`, `trunk_heights_m`; run from the repo root. The summary is in `docs/campod.md`, "Aim geometry". |
| [`tools/vio_param_sweep.py`](tools/vio_param_sweep.py) | offline VINS hyperparameter sweep + scoring ([#63](https://github.com/symmatree/coordinator/issues/63)): regenerates pose per config value via `vins_fusion_offline` in the estimator image (hermetic -> reproducible), scores each vs FC EKF with `vio_ekf_compare`, writes a provenance-stamped `<fixture>.<param>-sweep.json` in the flight dir. Runs on the dev/bench box (needs docker + the analysis deps). |
| [`tools/campod_mosaic_video.py`](tools/campod_mosaic_video.py) | the four campods' stills from one flight as a 2x2 4K video, NW/NE on top and SW/SE below rotated 180 degrees so the layout reads as seen from above, nose up; stills grouped by exposure second, each step labelled with UTC and (given `--fc-bin`) altitude. Writes `derived/campod-mosaic.mp4`. Needs ffmpeg and Pillow, plus pymavlink/pandas with `analysis/` on `PYTHONPATH` for `--fc-bin`. |

## The flight-analysis runner

[`runner.py`](runner.py) runs the per-flight set below over every flight on the NAS, or over one
named flight; its mechanics -- extraction, outputs, provenance and freshness -- are
[docs/flight-analysis-runner.md](../docs/flight-analysis-runner.md). An Argo workflow in
**`tiles`**, [`tanka/environments/flight-analysis/`](https://github.com/symmatree/tiles/tree/main/tanka/environments/flight-analysis),
clones this repo's `main` and runs it, nightly over every flight and on demand for one; that
environment holds the schedule, the NAS mount, the image and the placement. `instrument.sha` in `polisher.json` is the notebook's git
blob hash, so provenance follows the file, not the directory.

### What runs on every flight

| notebook | per | reads | writes |
|---|---|---|---|
| `time-sync.ipynb` | the flight, first | every `.bin`, every `captures/<node>/<session>/`, `ground/` | `derived/time-sync.{ipynb,json}`, `derived/time-sync-fc-map.csv`, figures |
| `flight-analysis.ipynb` | each `.bin`, after time-sync | the `.bin`, the paired coordinator session's `vehicle.tlog`, `ground/*.tlog*`, `derived/time-sync.json` | `flight-analysis-<stem>.{ipynb,json}`, `manifest.json`, `flight-analysis-<stem>.polisher.json` at the flight root; the `.json` carries the sortie times the per-pod notebooks read |
| `link-map.ipynb` | each `.bin` | the `.bin`, `captures/coordinator/*/collectd/`, `ground/backpack-metrics-*.json`, `ground/mlrs-*.tlog*` | `derived/link-map-<log>.{ipynb,html,png,json}` |
| `power-sensors.ipynb` | each `.bin` | the `.bin`, its `flight-analysis-<stem>.json` | `derived/power-sensors-<log>.{ipynb,json}`, figures |
| `vehicle-health.ipynb` | the flight | every `.bin`, every `captures/<node>/<session>/` | `derived/vehicle-health.{ipynb,json}`, figures |
| `vibration-spectrogram.ipynb` | each campod session with `accel-*.jsonl` | `captures/<pod>/<session>/`, the `.bin`, its `flight-analysis-<stem>.json` | `derived/vibration-spectrogram-<pod>.{ipynb,json,png}` |
| `image-sharpness-vs-motion.ipynb` | each campod session with stills | `captures/<pod>/<session>/`, the `.bin`, its `flight-analysis-<stem>.json` | `derived/image-sharpness-vs-motion-<pod>.{ipynb,json,png}` |

The pods' sessions arrive as `<node>_<session>.tar.zst` at the flight root (indexed by
`collected/<node>_<session>.json`); the runner extracts each into `captures/` -- the tar
paths are `<node>/<session>/...`, so the result is the canonical
`captures/<node>/<session>/` tree -- before running the per-pod notebooks.

Not per flight: the `vio-*` notebooks and `estimator-input-audit.ipynb` (VIO is not flown),
`ringdown.ipynb` (bench captures).

### What it does

The order, the inputs and outputs of each notebook, provenance and freshness are
[docs/flight-analysis-runner.md](../docs/flight-analysis-runner.md).

### Trigger a run (don't reinvent it locally)

```bash
argo submit -n flight-analysis --from workflowtemplate/flight-analysis \
  -p flight=<platform>/<flight> --watch
```

Run it for a flight as soon as it is collected; the nightly is the backstop
([docs/flight-analysis-runner.md](../docs/flight-analysis-runner.md), "One flight, now").

### Local papermill is a fallback, not the cron

You *can* run the notebook by hand (any venv with papermill):
`papermill analysis/flight-analysis.ipynb <out>.ipynb -p input_file <bin> -p debug false`.
But note it is **not** equivalent to the runner: it does **not** write `polisher.json`, and if you name
outputs differently (`flight-analysis.html` / the notebook's own `manifest.json`) they will sit *next to*
the runner's `flight-analysis-<stem>.ipynb` rather than replace them. Run the flight through the
workflow (above) so provenance and naming stay consistent.

## Repo split (who owns what)

| lives in | what |
|----------|------|
| **`coordinator`** `analysis/flight-analysis.ipynb` (here) | the per-flight FC-log analysis notebook (source of truth) |
| **`coordinator`** `analysis/runner.py` (here) | the runner: the per-flight set, its ordering, inputs, provenance and freshness |
| **`tiles`** `tanka/environments/flight-analysis/` | the nightly CronJob that runs it (schedule, NFS PV, placement) |
| **`tiles`** `containers/datascience-notebook-ssh/` | the runner image (papermill and the analysis libraries) |
| **`coordinator`** `analysis/` (here) | `parse_log()` helper + VIO-specific analysis (`vio-input-alignment.ipynb`) |

Rendered outputs are **derived data on the NAS**, not source-controlled (see
`fables/notebook-analysis/design-intent.md` and `coordinator/docs/calibration.md`).
