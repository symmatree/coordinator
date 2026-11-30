# coordinator-campod-camera

Capture container for the Rekon camera pod (Pi Zero 2 W + Camera Module 3 / IMX708). Pulls JPEG stills at a fixed cadence (default 1 Hz) and writes each frame plus a JSON metadata sidecar to the Zero's **local SD card** (never over USB -- the USB 2.0 bus is for commands only; see [`campod.md`](../../docs/campod.md)).

**Status: runs on a real Zero as of 2026-09-12; camera path still unproven (#247).** The image was pulled and started on campod-sw with no camera and no sensors attached. What that confirmed: libcamera `v0.5.2` initialises inside the container (so the Raspberry Pi apt archive pairing is right and the "no cameras" container gotcha does not apply), and the ADXL345 reader probes both chip selects and reports what it found. What is still unproven: everything downstream of a camera actually being present -- capture, the exposure cap, the focus control, and the accel data path. Node bring-up and maintenance: [docs/campod.md](../../docs/campod.md).

## What it does

- `campod-capture` (C++, `src/capture.cpp`) is what the stack runs: libcamera's C++ API, with the control loop from [`capture-common`](../capture-common/) shared with oak-capture. It captures every frame at the pinned frame duration and writes `<node>_<seq>_<utc>.jpg` + `.json` and a `frames.jsonl` ledger under `/captures/<node>/<session>/`, with the same environment, status document and sidecar fields as `capture.py`.
- `capture.py` is the picamera2 original, still in the image; `Exec=python3 /opt/campod/capture.py` in the quadlet runs it instead.
- The sidecar records `sensor_timestamp_ns` (libcamera `SensorTimestamp`, CLOCK_BOOTTIME at exposure) plus wall-clock and monotonic time -- the anchor for later PPK-style interpolation against ArduPilot pose logs. Georeferencing comes from GNSS, not here.

### campod-capture against capture.py

| | `capture.py` | `campod-capture` |
|---|---|---|
| ISP output | RGB888 (35.8 MB at 12 MP) plus a raw stream | YUV420 (17.9 MB), the Pi pipeline's StillCapture default |
| JPEG | simplejpeg on a copy of the frame, on an encoder thread | libjpeg-turbo straight from the camera's buffer, on the loop thread; the request is requeued after |
| Card write | its own thread, blocking when 4 frames are queued | capture-common's writer: tmp, fsync, rename; drops and counts when 4 are queued |
| Sidecar `monotonic_ns` | read after the copy | the exposure instant (SensorTimestamp) on CLOCK_MONOTONIC |
| Ledger `decision` | `paused` covered warmup too | `warmup` separately; also `dropped`, `encode_failed` |
| Status `frames_seen` | a number | `{"still": n}` |

Holding the request through the encode loses no frame while the encode is shorter than the
frame duration: with two buffers, the other is queued for the next frame. The stack's
duration is 1 s; capture.py's encode measured 389-422 ms from RGB. This one's is unmeasured.
- Clean shutdown on SIGTERM/SIGINT so `coord stop` / `docker stop` finishes the in-flight frame and stops the camera.

## Rolling shutter: turning a band pitch into a frequency

The IMX708 full-resolution mode is a **68 ms readout**, not the ~26 ms that older notes
carried -- 26.29 us is the *line* time, and the two got conflated. From the `imx708` kernel
driver, mode `4608x2592`: `line_length_pix = 0x3d20` (15648), `pixel_rate = 595200000`.

| | |
|---|---|
| line time | `15648 / 595200000` = **26.29 us** |
| readout, 2592 rows | **68.1 ms** |
| max frame rate (`vblank_default=58`) | 14.35 fps -- the published CM3 figure, which cross-checks the arithmetic |

So a jello band pitch of *R* rows is `f = 1 / (R x 26.29 us)`:

| line | band pitch | bands across the frame |
|---|---|---|
| ~120 Hz motor rev (E24) | ~317 rows | ~8 |
| 290-360 Hz blade-pass | 106-131 rows | 20-24 |

For reference the OAK-D's IMX378 reads out in 33 ms over 3040 rows (10.9 us line time), so
the same vibration writes **2.4x more bands** here. Binning is a lever if it ever matters:
`2304x1296` drops the line time to 13.36 us and the readout to 17.3 ms.

## Design choices

| Choice | Notes |
|--------|-------|
| Front-end: **picamera2** | Picked over `rpicam-apps` for frame-sync exposure (see below) and easy extension to the Phase 4 control API. |
| Base image | `debian:trixie-slim` + the **Raspberry Pi apt archive** (`archive.raspberrypi.com`) for matched, Pi-pipeline-aware libcamera + `python3-picamera2`. Stock Debian libcamera enumerates "no cameras" -- the one real container gotcha. **`RPI_SUITE` must match the suite the campod image is built from** (`dotfiles-symm/pi-image/build-image.sh`): the container's libcamera talks to the host kernel, so the two move together or not at all. |
| Camera passthrough | `privileged: true` + `/run/udev` (in `stacks/campod/compose.yaml`); fall back to explicit device mounts if enumeration fails. |
| Frame sync (the oddball bit) | The CM3 has no XVS hardware trigger, so multi-campod alignment uses libcamera **software sync** (one server/pacesetter, the rest clients), chosen by the required `CAMPOD_SYNC_LEADER`. The algorithm's parameters come from the tuning JSON, not from controls: the image carries the stock imx708 files with `rpi.sync` set to `ready_frame` 50 and `sync_period` 5 (libcamera's defaults are 100 and 30), generated at build time by `sync_tuning.py` and found through `LIBCAMERA_IPA_CONFIG_PATH`. |
| Exposure cap | libcamera has no max-AE-exposure control, and `FrameDurationLimits` can't stand in (the 12 MP mode's minimum frame duration is already ~70 ms). The lever is the exposure/gain split from libcamera 0.4: `ExposureTimeMode=Manual` + `ExposureTime` pins the shutter while `AnalogueGainMode=Auto` lets the AEGC make up the light in gain. Best-effort -- unsupported means a warning, not a crash, and the sidecar records what the sensor actually did. |
| Focus units | `LensPosition` is **dioptres** (1/metres): `0.0` infinity, `0.5` = 2 m, `2.0` = 0.5 m. Deliberately *not* the OAK-D's 0-255 VCM scale -- `OAK_STILL_FOCUS=125` would ask for 8 mm here. The stack sets `0.8` (1.25 m), the hyperfocal distance. |
| Build | arm64 in CI ([`.github/workflows/build-containers.yaml`](../../.github/workflows/build-containers.yaml)), pulled on the Zero -- never built on the Zero. |

## Config (in `stacks/campod/compose.yaml`)

| Var | Default | Meaning |
|-----|---------|---------|
| `CAMPOD_NODE_NAME` | the **host's** name, from `/etc/host-hostname` | label in filenames + metadata. Deliberately **not** the container's hostname, which is the container ID and changes on every recreate; the stack file bind-mounts the host's `/etc/hostname` so both readers can see it. Set nowhere -- a literal here is a per-unit value in a file describing four pods, which is what #272 was. |
| `CAMPOD_CAPTURE_DIR` | `/captures` | output dir (bind of `/var/lib/campod/captures`) |
| `CAMPOD_CAPTURE_HZ` | `1.0` | captures per second |
| `CAMPOD_CAPTURE_WIDTH` / `_HEIGHT` | `0` | `0` = sensor full resolution (4608x2592) |
| `CAMPOD_JPEG_QUALITY` | `90` | JPEG quality 1-100 |
| `CAMPOD_STILL_MAX_EXPOSURE_US` | `1000` | caps the shutter; `0` = uncapped AE |
| `CAMPOD_STILL_FOCUS` | `infinity` | `infinity` \| lens position in **dioptres** |
| `CAMPOD_CAMERA_MAKE` | required | EXIF Make of every still; Model is the pod's name |
| `CAMPOD_LENS_FOCAL_MM` | required | EXIF FocalLength, mm |
| `CAMPOD_LENS_FOCAL_35MM` | required | EXIF FocalLengthIn35mmFilm, width-based (focal x 36 / sensor width) |
| `CAMPOD_SYNC_MODE` | `off` | `off` \| `server` \| `client` (Phase 3) |

## ADXL345 vibration logging (#211)

`accel/` (a Go binary, `campod-accel`) reads one or more ADXL345s over SPI and writes batched samples as JSONL
into the **same session directory** as the frames, on the **same kernel clock** -- which
is the whole point: accelerometer and camera share one host, so correlating them needs
no NTP, no PPS, and no network.

**Nothing to enable and nothing to configure.** It probes both chip selects and logs
whichever answers. SPI has no enumeration -- `/dev/spidev0.0` and `0.1` exist on every
campod once `dtparam=spi=on` is in the image, wired or not -- so a `DEVID` read is the only
presence test there is, and the reader does it anyway. Chip select is the identity: **CE0 is
the camera-colocated sensor, CE1 the arm-end one**, by wiring convention.

**Its own container**, off the same image, so a missing sensor or a bad joint cannot cost
you the frames and neither program shares a signal path with the other. Docker's restart
policy is the recovery path: each run re-probes, so a sensor connected mid-session appears
on the next restart. There is no mid-run rediscovery.

Both containers name their output directory from the kernel `boot_id`, so they agree on a
path without anything handing it between them. A session is therefore a boot: restarting
one container inside a boot re-enters the same directory, which is not a supported case.

| Var | Default | Meaning |
|-----|---------|---------|
| `CAMPOD_ACCEL_SEPARATION_M` | *(empty)* | camera-to-arm baseline in metres, recorded in the run header. The only input, because it is a per-vehicle **measurement** rather than a tuning knob. |
| `CAMPOD_ACCEL_SYNC_KIB` | `128` | bytes buffered before kicking writeback; `0` stops kicking altogether. |

ODR (3200 Hz), range (±16 g) and SPI clock (3 MHz) are defaults in `accel/main.go`, each
with the reasoning beside it. They are derived from the datasheet rather than chosen, and in
normal operation a different value would need the argument changed, not the config. They are
nevertheless overridable by environment variable (`CAMPOD_ACCEL_ODR_HZ`, `_RANGE_G`,
`_SPI_HZ`, `_DRAIN_AT`, `_POOL`) for one narrow purpose: identifying artifacts requires
sweeping them, and a rebuild-and-redeploy per point makes that experiment impractical. They
are set nowhere in the stack file, so the deployed configuration is the derived one.

**There is no poll rate any more.** The reader alternates between the two devices and drains
each at a fill threshold, so there is no fixed cadence to fall behind — and nothing at a
fixed frequency for an acquisition artifact to land on. The old 200 Hz poll produced a line
at exactly 200 Hz in every spectrum.

### Why Go

Not for the reason this originally said. The first version of this section claimed the
Python reader was slow because py-spidev issues one ioctl per FIFO entry, and that batching a
whole drain into one `SPI_IOC_MESSAGE` would collapse the overhead. **Measured, it collapsed
nothing** -- 103.5 µs/sample batched against 105.5 µs unbatched. And the part's protocol says
it never could: popping one FIFO entry requires a complete read of `DATAX0..DATAZ1`, and
address auto-increment runs into other registers rather than advancing the FIFO, so 32 entries
is 32 SPI transactions however they are packaged. Batching saves 32 *syscalls*, which turned
out to be about 2 µs of the 103.5.

What actually mattered was **the SPI clock**, and the reason we could raise it. Measured on
campod-se, two devices at ODR 3200 over 30 s:

| SPI clock | delivered | overruns |
|---|---|---|
| 1.5 MHz | 2698/s (84%) | 2516 of 2530 batches |
| **3 MHz** | **3246/s (100%)** | **3** |
| 6 MHz | 3249/s (100%) | 2 |

1.5 MHz was chosen specifically to stay under the 1.6 MHz above which AN-1025 requires
deasserting CS to guarantee the 5 µs FIFO-pop delay, and the comment beside it said "do not
raise this". That was the bottleneck. This reader sets `cs_change` and `delay_usecs`
per transfer, satisfying the delay explicitly, which is what makes 3 MHz legal. Per-sample
cost there decomposes as 18.7 µs of clock plus 29.6 µs fixed per transaction.

So the honest summary: Go bought the ability to build a proper multi-transfer SPI message with
explicit inter-transfer delays, and that unlocked the clock. It did not buy fewer transactions,
because there are none to save.

There is **no fill threshold and no fixed poll rate.** The reader alternates between devices
and takes whatever each has -- typically 2-3 entries. An earlier version waited for 16 and that
was a bug: after draining both, neither met the threshold, so the loop slept the 5 ms it takes
to reach 16, then spent 6.6 ms draining. A 12 ms cycle against a FIFO that fills in 10 ms, so
99% of batches came back flagged and 14% of samples were lost. Waiting gains nothing anyway,
since per-sample cost is fixed per transaction rather than per drain.

Writes happen on their own goroutines behind a preallocated batch pool, and the handoff is
non-blocking: if the writer falls behind, a batch is dropped and counted rather than stalling
the capture loop. Blocking the drain would cost the hardware FIFO -- samples gone before any of
our code runs -- to protect samples already in hand. The writer goroutine fsyncs every 10 s
while writing, at disarm, and at close; the capture loop keeps draining into the pool while
it waits.

### Why spidev and not the IIO driver

Checked, not assumed. There **is** a stock `i2c-sensor,adxl345` overlay, and the mainline
IIO driver gained FIFO + watermark support in kernel 6.16 -- but **Pi OS does not ship
it**. The Raspberry Pi archive's `Contents-arm64` lists only
`drivers/input/misc/adxl34x*.ko` (the legacy *input* driver: `/dev/input` events, no IIO
buffer) for every kernel through 6.18.39, and `CONFIG_ADXL345_SPI` appears in no bcm27xx
defconfig. There is no SPI overlay for the part, and generic `anyspi` cannot express
`spi-cpol`/`spi-cpha` (this part is mode 3) or `interrupt-names` -- without which the IIO
driver forces `FIFO_BYPASS` and exposes no buffer. Even with the module built it pushes
X/Y/Z with **no `IIO_TIMESTAMP` channel**, so the timestamps would still be ours to make.

Consequence worth stating plainly: **the INT wire is not needed.** Two fewer conductors
through the camera sandwich.

### Settings that are not arbitrary

| Choice | Why |
|---|---|
| **mode 3, <= 1.5 MHz** | Datasheet: CPOL=1/CPHA=1, 5 MHz ceiling. Separately, 5 us must elapse between FIFO sample reads, and *"for SPI operation at 1.6 MHz or less, the register addressing portion of the transmission is a sufficient delay"* -- so staying under 1.6 MHz removes the CS-deassert dance entirely. A 32-sample drain is 1.2 ms; the FIFO takes 10 ms to fill. |
| **ODR 3200** | The part's native internal rate, so nothing is decimated on the way out. Lower ODRs decimate through a filter the datasheet does not characterise, adding aliasing you cannot separate afterwards. |
| **+/-16 g** | In FULL_RES the scale factor is a constant **3.9 mg/LSB at every range** -- bit depth grows instead (10 bits at 2 g, 13 at 16 g). The wide range is free, and the design doc's own "tens of microns at ~330 Hz" works out to **4-9 g**, so clipping is live. Check the data for rail-hits; do not change parts pre-emptively. |
| **Batch timestamps, raw LSB** | Each FIFO batch carries `CLOCK_BOOTTIME` (matching the camera's `SensorTimestamp`) and `CLOCK_MONOTONIC`, plus the cumulative sample index. Per-sample times are **not** computed here: the datasheet specifies no tolerance on the part's internal clock, so the effective ODR is fitted offline by regressing index against batch time. Baking in a nominal rate would lose the evidence needed to correct it. |
| **Self-test at startup** | Electrostatically actuates the sensor and checks the deflection lands inside the datasheet's per-axis g limits. Catches a cold joint or dead part before the airframe leaves the ground, rather than after a flight of zeros. Logged pass/fail with the measured deltas; a failure warns and keeps logging -- suspect data beats no data. |

### Why two sensors, and why the separation matters

One pixel of image shift on the CM3 is **282 urad** of camera rotation but **705 um** of
camera *translation* at a 2.5 m hover -- rotation is roughly a thousand times more
efficient at writing rolling-shutter banding. A single accelerometer senses rotation only
through its lever arm and under-reads it. Differential acceleration across a known
baseline is the rotational signature:

    theta = (delta_a / d) / (2*pi*f)^2

At 120 Hz over a 150 mm baseline, 1 g of differential acceleration is 115 urad, or
**0.41 px** of image shift. Which is why `CAMPOD_ACCEL_SEPARATION_M` needs a measured number
and "near the end of the arm" will not do.

### Output

`/captures/<node>/<session>/accel-<label>.jsonl` -- one header record (device, ODR,
range, scale, self-test result, separation), then one record per FIFO batch:

```json
{"t":"b","i":320,"boot_ns":...,"mono_ns":...,"n":32,"ovr":false,"x":[...],"y":[...],"z":[...]}
```

Append-only, through a 256 KiB buffer per file, fsynced every 10 s while writing and at
disarm: a power cut costs up to the last 10 s, not the file. At 3200 Hz each file grows at
about 250 kB/s (measured 2026-11-30, bench-20261130-two-cameras).

## Runtime

```bash
# On the Zero, after host bootstrap (site.yaml run against it with device_role=campod).
# campod-camera carries no compose profile, so this just works:
coord pull
coord start
coord logs -f campod-camera     # expect: "capture: node=... size=4608x2592 hz=1.0 ..."
ls /var/lib/campod/captures/    # frames accumulating under <node>/<session>/
```
