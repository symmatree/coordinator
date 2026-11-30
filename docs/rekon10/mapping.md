# Mapping pipeline

[Back to index](README.md)

Post-processing path from raw captures to photogrammetric products. Hardware, sync, and capture-side concerns live in the topic docs linked below.

---

## Inputs

- **Synchronized image bursts** from the campod cameras (Pi Zero 2 W + Arducam B0310, rolling shutter). Capture geometry, aim angles, and overlap targets: [campod.md](../campod.md).
- **Synchronized capture timestamps** from each Pi Zero. Timestamps are phase-locked to the shared **DS3234** epoch via SQW PPS + chrony on the camera pods; see [campod-software.md](../campod-software.md), *Time distribution: chrony + PPS*.
- **ArduPilot high-rate pose log** (50-100 Hz) covering the capture window, for post-hoc pose interpolation. Logging on the FC: [ardupilot.md](ardupilot.md).
- **RTK positions** where available from the F9P; VIO-fused pose during GPS-degraded intervals (see [oak-d-mount.md](oak-d-mount.md)).

## Processing

- **PPK-style timestamp interpolation:** Each image's capture timestamp (RTC-synced) is interpolated against ArduPilot's pose log to assign a pose (position + attitude) at shutter time. Captures do not need to be aligned to FC log ticks; the sub-ms PPS-locked timestamps make interpolation clean. Precision math for the timing/pose tie-in lives in [campod-software.md](../campod-software.md) (*Software sync only*, *Time distribution: chrony + PPS*).
- **OpenDroneMap (ODM):** Primary photogrammetry pipeline.
- **Rolling shutter correction:** Enabled in ODM, fed the per-camera sensor readout parameters. Motivation and per-camera analysis: *Rolling shutter*, below.

## Rolling shutter

The campod cameras' sensor and readout are in [campod.md](../campod.md), *Rolling shutter*: 68.1 ms
over 2592 rows. This section is what that means for mapping.

### "Has RS" vs "has RS problems"

The DJI Mini 3 Pro also has a rolling shutter sensor. It was flown at 5.6 m/s (20 km/h) at 25 m AGL for house-mapping experiments documented in [experiments-house-model.md](https://github.com/symmatree/fables/blob/main/Datasets/experiments-house-model.md). The best result (house-2) reconstructed 400/446 shots with 0.86 px reprojection error, **without rolling shutter correction enabled in ODM**. The problems identified exhaustively in that document -- autofocus locking on treetops, nearfield parallax, turnaround gimbal instability, boundary tuning -- are not rolling shutter artifacts. RS correction was never enabled because there was no evidence it was needed.

How the Rekon array at 3-5 m/s compares with the DJI at 5.6 m/s depends on the two readout times; the DJI's is not recorded here.

### Forward-flight displacement

At 3-5 m/s with the 68.1 ms readout: 20-34 cm of physical camera displacement during readout. At ~1 cm GSD this is 20-34 pixels of systematic affine shear (parallelogram distortion). This is predictable, not random, and is exactly what ODM's rolling shutter correction models.

### Look-angle geometry

The simple "v * t_readout" is the naive worst case. Actual RS displacement per pixel depends on the angle between the velocity vector and each camera's line of sight.

With all 8 cameras at -70 degrees depression, the depression is steep enough that the geometry is still nadir-like: the cos^2 correction factor ranges from 0.88 (near-along-track cameras like NNE) to ~0.94 (cross-track cameras like ENE). The cross-track cameras (ENE, ESE, WSW, WNW) see the most RS because forward velocity is nearly perpendicular to their line of sight. The along-track cameras (NNE, SSE, SSW, NNW) see ~6% less RS because some velocity is along their line of sight.

The DJI comparison is slightly conservative: the DJI at -70 forward-facing had its velocity partially along the LOS, giving it ~12% less RS than pure nadir. The Rekon's cross-track cameras are modestly worse off. Net: the geometry alone puts the Rekon's cross-track cameras within about 12% of the DJI; the readout times decide the rest. Enabling RS correction in ODM is free accuracy, especially for the cross-track cameras.

### Processing: ODM rolling shutter correction

ODM supports `--rolling-shutter` with a readout time parameter. The IMX708 readout is 68.1 ms over 2592 rows (above). Enabling RS correction is a free accuracy improvement -- it models the affine shear and removes it from the bundle adjustment.

## Under-canopy product considerations

Under-canopy legs are bounded by the ice-hole pattern so each leg begins and ends at an RTK-Fixed position. The mapping error budget (post-hoc, forgiving) is deliberately separated from the flight-safety budget (real-time, coarse). See [canopy-ops.md](canopy-ops.md), *Two separate error budgets*, for how VIO drift interacts with post-processing endpoint constraints rather than with real-time navigation.

The post-hoc endpoint-constrained reconstruction is being prototyped as an **offline global (batch) factor-graph solve** over the recorded feature motions with GPS priors at the leg endpoints (intermediate GPS withheld) -- coordinator [#59](https://github.com/symmatree/coordinator/issues/59). Early measurement (GPS-good backyard proxy) puts stereo-only drift at tens of cm over 10-20 m legs; see [canopy-ops.md](canopy-ops.md), *Planning interval*, and coordinator [`vio-quality-experiments.md`](../../analysis/vio-quality-experiments.md). This is the mechanism that turns each leg's VIO into a georeferenced trajectory for ODM.

## Design rationale (synchronized multi-camera vs single-camera baseline)

Why the Rekon's mapping architecture is multi-camera synchronized rather than a single gimballed camera making repeated passes is framed in [rekon-design.md](rekon-design.md) and grounded in the single-camera DJI Mini 3 Pro experiments in [`../../Datasets/experiments-house-model.md`](https://github.com/symmatree/fables/blob/main/Datasets/experiments-house-model.md).

### Multi-camera spatial advantage

8 cameras with inter-camera overlap provide the dense feature matching that RS correction models rely on. This is coverage a single-camera platform cannot match.

### Multi-camera temporal advantage

This is arguably the most important advantage of the synchronized array.

With PPS-synchronized capture (microsecond alignment via chrony), all 8 cameras freeze the scene at the same instant. A single camera (like the DJI) doing two crosshatch passes captures the same area minutes apart -- shadows shift, leaves move, twigs change position between passes.

The matching problems identified in the DJI experiments (nearfield parallax, "parallax soup," wind-induced twig movement, inconsistent features across captures) are fundamentally **single-camera sequential problems**. With synchronized multi-camera capture:

- **Twig features are frozen** at one physical position across all 8 images. Within a single synchronized capture, even transient nearfield objects are perfectly stable features.
- **Intra-pod stereo baseline** (~4-5 inches between cameras in the same pod) produces small, manageable parallax even for nearfield objects, vs meters of baseline between sequential single-camera captures.
- **Forward-and-back cameras** capture opposite sides of a tree within seconds of passing overhead, vs a lawnmower grid where front and back come from different passes (a full track-width of lateral displacement, minutes apart).
- **Feature tracks** may not extend across captures taken seconds later (wind moves things), but within each synchronized burst the stitching web should be far more robust than sequential grids.

## TODO

- Document the exact ODM invocation / config (rolling-shutter params per camera, GCP handling, feature-matching tuning).
- Document how per-camera sensor readout parameters are measured/validated for the Camera Module 3 units in use.
- Document the inter-camera extrinsic calibration procedure and how it is consumed by ODM.
- Define what "mission deliverable" means (point cloud, mesh, orthomosaic, DEM) per use case and the corresponding ODM output selection.
