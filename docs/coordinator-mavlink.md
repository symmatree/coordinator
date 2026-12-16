# coordinator-mavlink

The coordinator's MAVLink endpoint on the FC link. It publishes the FC's arm state and link
health to files the rest of the coordinator reads, records what the FC sends for each session,
measures the coordinator's clock against the FC's, and sends the front panel's line to the FC.
Source: [`containers/coordinator-mavlink/`](../containers/coordinator-mavlink/). Unit:
[`stacks/coordinator/coordinator-mavlink.container`](../stacks/coordinator/coordinator-mavlink.container),
part of `coordinator-stack.target`.

The router also carries a visual-odometry pose path to the FC. Nothing in the deployed stack
produces a pose and the FC has `VISO_TYPE` 0, so that path is idle
([coordinator#313](https://github.com/symmatree/coordinator/issues/313)); it is described under
[The pose path](#the-pose-path) below.

## The FC link

The router opens `/dev/ttyAMA0` at 3 Mbaud. On the FC that is `SERIAL4`, `SERIAL4_PROTOCOL` 2
and `SERIAL4_BAUD` 3000000 (`ardupilot/inputs/ekf-vio.param`), which makes it MAVLink channel MAV2.
The `MAV2_*` stream rates in that fragment and in `logging-notify-misc.param` set what the FC
streams to the router.

Every reader of the port opens it at the same rate: the router (`MAVLINK_BAUD` in
`stacks/coordinator/coordinator-mavlink.container`), and `coord fc-log`, `coord fc-params`,
`coord fc-mission` and `coord fc-reboot` (`COORD_FC_BAUD`, default 3000000). The FC takes a new `SERIAL4_BAUD` at its
next boot, so a rate change is a fragment push over the old rate, a converge of the
coordinator, then a power cycle. Until both ends match nothing talks to the FC;
`COORD_FC_BAUD=<old rate>` on a `coord fc-*` command reaches it meanwhile.

The quadlet maps the real node, not the `/dev/serial0` symlink, because a device mapping does
not follow a symlink. The UART itself (`enable_uart=1`, `dtoverlay=disable-bt`, no serial
console) comes from the coordinator image in dotfiles-symm
(`pi-image/roles/coordinator/config.append.txt`); the `coordinator-hardware` Ansible role masks
the serial gettys on it.

The router sends its own `HEARTBEAT` once a second as `MAV_TYPE_ONBOARD_CONTROLLER`, source
system 1, component `MAV_COMP_ID_VISUAL_INERTIAL_ODOMETRY`.

## Files it publishes

All three live in `/var/lib/coordinator/ipc` on the host (mounted at `/tmp` in this container,
at `/ipc` in the others) and are replaced atomically (write a temp file, rename).

| File | Written | Contents | Read by |
|------|---------|----------|---------|
| `fc_armed` | at startup (`0`), and on each change of the FC's armed flag | `1` or `0` | coord-rtc (`COORD_RTC_ARM_FILE`) |
| `fc_collect` | at startup (`0`), and on each change of the FC's `NAMED_VALUE_FLOAT` "collect" (`ardupilot/scripts/payload-collect.lua`, which relays a mission's markers and `coord collect`; coordinator#970) | `1` or `0` | pod-link (`POD_LINK_COLLECT_FILES`), oak-capture (`OAK_CAPTURE_FLAGS`), coord-rtc (`COORD_RTC_COLLECT_FILES`) |
| `collect_request` | by `coord collect start\|stop`, never by the router; it reads it (`MAVLINK_COLLECT_REQUEST_FILE`) and sends the FC one `COMMAND_LONG` `MAV_CMD_USER_1` (param1 1 or 0) per write, not what is there when it starts | `start` or `stop` | the router |
| `fc_link` | at startup, on every FC heartbeat, and at most once a second while junk arrives | JSON: `boot_id`, `last_heartbeat_mono_s` (`time.monotonic()`, `null` until the first heartbeat), `heartbeats`, `bad_data`, `bad_bytes` | pod-link, which carries it on the bus ([pod-bus.md](pod-bus.md)) |
| `fc_time` | at most every `MAVLINK_FC_TIME_PERIOD_S` | one line: `utc_minus_raw_us rtt_us raw_us boot_id fc_uptime_us` | coord-rtc ([time-base.md](time-base.md)) |

The armed flag comes from the `base_mode` of every `HEARTBEAT` that is not from a GCS. At each
disarm the router calls `sync()`, so a flight's captures are on the card before the power pull
that usually follows.

`fc_link` counts `bad_data` and `bad_bytes`: what arrived on the wire and did not parse as a
frame. The arm file reads `0` for a disarmed FC and for a silent wire alike; `fc_link` is what
tells them apart.

`fc_time` is UTC against this box's `CLOCK_MONOTONIC_RAW`. It is written only when both halves
are in hand: a `SYSTEM_TIME` with a non-zero UTC (zero until the FC has a GPS fix) and a reply
to the router's own `TIMESYNC` request no older than `MAVLINK_TIMESYNC_MAX_AGE_S`. `SYSTEM_TIME`
gives the FC's own UTC-minus-boot-clock with no link latency in it; the `TIMESYNC` round trip
gives this box's offset to the FC's boot clock with the one-way delay cancelled. It is measured
against the raw clock because chrony slews the realtime clock when the chip is written
(coordinator#593). It is not a chrony input.

## Time sync

Two exchanges run on the link.

- **The router's own request**, every `MAVLINK_TIMESYNC_PERIOD_S`: `TIMESYNC` with `tc1` 0 and
  `ts1` its realtime clock in ns. The FC replies with its boot clock in `tc1` and `ts1` echoed;
  the router matches the reply by `ts1` and takes the offset at the midpoint of the round trip.
  That offset feeds `fc_time` and `fc_time.jsonl`.
- **The FC's requests.** The router answers each `TIMESYNC` with `tc1` 0 with its realtime clock
  in ns, echoing `ts1`, and logs the exchange to `timesync.jsonl`.

## Session files

With `COORD_CAPTURES_DIR` set (the quadlet sets `/captures`, which is
`/var/lib/coordinator/captures` on the host), the router writes three files into
`<COORD_CAPTURES_DIR>/<node>/<boot-id>/`, the session that collection picks up
([flight-data-layout.md](flight-data-layout.md)). The node is the host's name, from the
bind-mounted `/etc/hostname`; the boot id is the kernel's. Empty disables all three.

- **`vehicle.tlog`** -- every frame the FC sends, in standard tlog format: an 8-byte big-endian
  wall-clock microsecond timestamp, then the raw frame. Bytes that do not parse as a frame are
  left out and counted in `fc_link`.
- **`timesync.jsonl`** -- one line per FC `TIMESYNC` request answered:

  | field | what |
  |-------|------|
  | `fc_ts1_ns` | the FC's clock, echoed from its request |
  | `tc1_realtime_ns` | the `CLOCK_REALTIME` value the router replied with |
  | `monotonic_ns` | `CLOCK_MONOTONIC`, read next to the reply |

  `monotonic_ns` is the clock the coordinator's capture sidecars stamp frames with, so these
  lines place a coordinator capture on the FC log's timeline without going through wall time.
- **`fc_time.jsonl`** -- one line per `fc_time` write: `offset_us` (the FC's UTC minus this
  box's realtime clock), `rtt_us`, `fc_boot_us`, `fc_unix_us`, `local_us`. Nothing on the device
  reads it; it dates the session afterwards.

How these are read against the FC's dataflash log:
[flight-data-interpretation.md](flight-data-interpretation.md).

## Panel text

`sh1106-display` writes the front panel's line to `/var/lib/coordinator/ipc/panel_text` every
second (coordinator#683). While that file is less than 5 s old, the router sends its line to the
FC as a `STATUSTEXT` at severity INFO, truncated to 50 characters, when it changes and every
`MAVLINK_PANEL_TEXT_PERIOD_S`. The FC passes it to the ground and logs each one it receives as a
`MSG`.

## The pose path

The router binds the datagram socket `/tmp/chobits_server` and, for each pose that arrives,
sends the FC `VISION_POSITION_ESTIMATE` and `VISION_SPEED_ESTIMATE`. No stack runs an estimator
that writes to it, and `VISO_TYPE` is 0 (`ardupilot/inputs/ekf-vio.param`), so the FC would not
fuse what it sent (coordinator#313). The design:

- **Contract.** Length-detected: v1 `float[10]` (quat `w,x,y,z`, pos `x,y,z`, vel `x,y,z`); v2
  `float[12]`, v1 plus `reset_counter` and `feature_count`. The producer side is
  [vio-integration.md](vio-integration.md).
- **Frame.** Position and velocity both go out as `(x, -y, -z)`, the ENU/FLU to NED/FRD flip of
  the [chobitsfan/mavlink-udp-proxy](https://github.com/chobitsfan/mavlink-udp-proxy)
  reference the router was ported from. Attitude is the quaternion converted to euler without a
  NED correction; it is unused while `EK3_SRC_YAW` is compass.
- **Velocity is dPos/dt**, because the estimator's velocity is zero in stereo-only mode
  ([vins-stereo-only.md](vins-stereo-only.md)). dt is the router's `time.monotonic()` receipt
  interval. No velocity is sent for the first pose, for a dt under 1 ms, or for a pose that
  bumps `reset_counter`. Against the FC's EKF velocity it measured about 0.15 m/s 1sigma with a
  stationary error (coordinator#62).
- **Reset.** `reset_counter` is forwarded on `VISION_POSITION_ESTIMATE` so the FC resets
  position rather than gating the jump (coordinator#67); `ATT_POS_MOCAP` hard-codes it to 0.
- **Position covariance grows**: `posErr = MAVLINK_POS_NSE_BASE + MAVLINK_POS_DRIFT_K *
  path_len`, `path_len` being metres travelled since the last reset, plus
  `MAVLINK_POS_FEAT_K / max(feature_count, 1)` when that gain is above 0 (it is 0; coordinator#124),
  capped at `MAVLINK_POS_NSE_MAX`. It goes out as `posErr^2 / 3` on each of the x, y, z
  diagonal entries, so that the FC's `sqrt(cov[0]+cov[6]+cov[11])` recovers `posErr`.
- **Velocity covariance** is sent the same way from `MAVLINK_VEL_NSE`, and the FC ignores it:
  it fuses velocity at `VISO_VEL_M_NSE`.

What the FC does with these messages -- the covariance it reads, the floors and caps, the gates,
the reset -- is [ardupilot-extnav-fusion.md](ardupilot-extnav-fusion.md).

## Configuration

`MAVLINK20=1` is set in-process before the pymavlink import, so frames go out as MAVLink2 and
carry the covariance and `reset_counter` extensions.

| Env / arg | Code default | Quadlet | Meaning |
|-----------|--------------|---------|---------|
| `MAVLINK_DEVICE` / `--device` | `/dev/serial0` | `/dev/ttyAMA0` | FC link; `udpout:host:port` for the harness |
| `MAVLINK_BAUD` / `--baud` | 3000000 | 3000000 | UART baud |
| `OAK_ARM_FILE` | `/tmp/fc_armed` | `/tmp/fc_armed` | arm file |
| `MAVLINK_COLLECT_FILE` | `/tmp/fc_collect` | `/tmp/fc_collect` | the FC's collect file |
| `MAVLINK_FC_LINK_FILE` | `/tmp/fc_link` | `/tmp/fc_link` | link-health file |
| `MAVLINK_FC_TIME_FILE` | `/tmp/fc_time` | `/tmp/fc_time` | UTC-offset file for coord-rtc |
| `MAVLINK_FC_TIME_PERIOD_S` | 16 | | minimum interval between `fc_time` writes |
| `MAVLINK_TIMESYNC_PERIOD_S` | 8 | | interval between the router's own `TIMESYNC` requests |
| `MAVLINK_TIMESYNC_MAX_AGE_S` | 60 | | oldest `TIMESYNC` reply `fc_time` may use |
| `MAVLINK_PANEL_TEXT_FILE` | `/tmp/panel_text` | `/tmp/panel_text` | front panel's line |
| `MAVLINK_PANEL_TEXT_PERIOD_S` | 30 | | resend interval for an unchanged line |
| `COORD_CAPTURES_DIR` | empty (off) | `/captures` | captures root for the session files |
| `MAVLINK_POSE_SOCKET` / `--socket` | `/tmp/chobits_server` | | pose datagram socket |
| `MAVLINK_SRC_SYSTEM` / `--source-system` | 1 | | MAVLink source system |
| `MAVLINK_SRC_COMPONENT` / `--source-component` | `MAV_COMP_ID_VISUAL_INERTIAL_ODOMETRY` | | MAVLink source component |
| `MAVLINK_VEL_NSE` / `--vel-nse` | 0.15 | | velocity 1sigma sent (m/s) |
| `MAVLINK_POS_NSE_BASE` / `--pos-nse-base` | 0.30 | | position 1sigma at a reset (m); `MAVLINK_POS_NSE` is an alias |
| `MAVLINK_POS_DRIFT_K` / `--pos-drift-k` | 0.02 | | position 1sigma growth per metre since reset |
| `MAVLINK_POS_NSE_MAX` / `--pos-nse-max` | 100.0 | | cap on position 1sigma (m) |
| `MAVLINK_POS_FEAT_K` / `--pos-feat-k` | 0.0 | | feature-starvation gain (0 = off) |

## Testing

- **`containers/coordinator-mavlink/test_router.py`** runs the real router against a pty and
  asserts: the `VISION_POSITION_ESTIMATE` and `VISION_SPEED_ESTIMATE` values for three v2 poses
  (flip, dPos/dt, growing covariance zeroed at a reset, `reset_counter`, no velocity on the reset
  sample); the `TIMESYNC` reply and its `timesync.jsonl` line; the router's own `TIMESYNC`
  request and the `fc_time` it yields; `fc_link` after a heartbeat and after junk; the
  `STATUSTEXT`; and that `vehicle.tlog` reads back clean. The image build runs it.
- **`harness/test_router_stack.py`** drives the real router over `udpout` into a fake FC
  (`harness/fake_fc.py`) and runs in CI (`.github/workflows/stack-smoke.yaml`).
  **`harness/test_router_telem.py`** round-trips frames through the tlog writer. See
  [harness/README.md](../harness/README.md).
