# harness

Scripts that drive the fleet through fleet-control, and hardware-free tests of the coordinator
code they depend on. Each script's docstring is its documentation; this is the index.

## Fleet workflows

Each runs as a WorkflowTemplate in tiles (`tanka/environments/fleet-control/main.jsonnet`), in
the fleet-control image. The docstring gives the submit command, the stages, and why each wait
is there.

| File | Role |
|------|------|
| `bench_cycle.py` | The bench simulated-flight cycle, the `bench-simflight` workflow: converge, reboot, ready, arm, window, disarm, collect. The procedure and what to read in the bundle: [docs/campod.md](../docs/campod.md), "Running it". |
| `set_rtc.py` | Sets the coordinator's DS3234 from the cluster node's clock when there is no GPS, the `set-coordinator-rtc` workflow. Why the chip is written this way: [docs/time-base.md](../docs/time-base.md). |
| `test_bench_cycle.py` | The decisions `bench_cycle.py` makes (session choice, liveness, pod readiness, retries, the disarm landing), tested without a fleet. |
| `test_set_rtc.py` | The decisions `set_rtc.py` makes (reading the chip, the offset after), tested without a coordinator. |

## Router tests

| File | Role |
|------|------|
| `test_router_telem.py` | The router's coordinator-side tlog: encodes real MAVLink frames, runs them through `log_frame`, and reads the file back with pymavlink. |

Each test runs with `python3 harness/<file>` and exits non-zero on a failure. The router tests
need `pymavlink` (the pinned `containers/coordinator-mavlink/requirements.txt`).

## VIO harness

VIO is in no stack; removing the mechanism is
[coordinator#313](https://github.com/symmatree/coordinator/issues/313). These pieces test the
router's vision lane and replay recorded estimator input. The design is coordinator#35.

| File | Role |
|------|------|
| `fake_fc.py` | Fake flight controller: a pymavlink `udpin` endpoint. Receives the vision messages, exposes them for assertion, runs the FC side of the `TIMESYNC` handshake. Importable, or run standalone to watch a stream. |
| `pose_replayer.py` | The inverse of `vio-pose-tap`: *sends* `float[10]` pose datagrams into `chobits_server` so the router forwards them. Reads `vio-pose-tap` CSV or console-format logs. |
| `test_router_stack.py` | Spawns the real `router.py` over `udpout`, replays distinct poses, and asserts `VISION_POSITION_ESTIMATE` / `VISION_SPEED_ESTIMATE` values and the axis flip per pose, then the timesync reply. Runs in CI (`.github/workflows/stack-smoke.yaml`). |
| `input_replayer.py` | Decodes a `vio-ipc-record` fixture (`<ddHI>` frames + `.json` manifest), sorts by `t_mono`, and re-sends the raw `chobits_imu`/`chobits_features` payload bytes into a running real `vins_fusion`. |
| `test_input_replayer.py` | Hardware-free test for `input_replayer`: a synthetic fixture into fake input sockets, asserting byte-exact, correctly-routed, `t_mono`-ordered delivery. Runs in CI. |
| `sitl_extnav/` | ArduPilot SITL with ExtNav as the position source, fed through the real router: EKF3's response to the VINS `reset_counter`. Its own [README](sitl_extnav/README.md). |
| `sitl_mission/fly_mission.py` | flies a mission file in ArduCopter SITL with the FC's values for the named parameters, and reports per item how long it was current, its headings, the time turning and still, and the drift. Used for [`ardupilot/missions.md`](../ardupilot/missions.md). |

### Router half

```
pose datagrams -> [REAL router.py] --udpout--> MAVLink --> [fake FC (udpin)]
```

```sh
python3 harness/test_router_stack.py                  # built-in synthetic poses
python3 harness/test_router_stack.py path/to/pose-log # also replay a real capture
```

`ROUTER_PY` overrides where `router.py` is found (defaults to the repo tree, then
`/opt/coordinator/router.py` for running inside the coordinator-mavlink image).

By hand, three shells:

```sh
# 1. fake FC
python3 harness/fake_fc.py --port 14550
# 2. real router -> fake FC over UDP (no serial)
python3 containers/coordinator-mavlink/router.py \
    --device udpout:127.0.0.1:14550 --socket /tmp/chobits_server --source-component 197
# 3. replay a captured pose stream into the router's socket
python3 harness/pose_replayer.py --socket /tmp/chobits_server path/to/pose-log
```

`pose_replayer` honors `vio-pose-tap` CSV timestamps (scale with `--speed`), falls
back to `--rate` Hz for console-format logs, or `--fast` for bulk/batch replay.

Value asserts on the synthetic poses are exact (the router is a pure transform). Replaying a
*captured* stream asserts only that it flows through without crashing.

### Estimator half

```
vio-ipc-record fixture -> [input_replayer.py] -> chobits_imu / chobits_features
    -> [REAL vins_fusion] -> chobits_server -> [vio-pose-tap] -> pose CSV
```

Needs the `coordinator-vio-estimator` image running alone, with its input sockets bound and
nothing else writing to them; no stack defines it. Run vins with `multiple_thread: 0` for a
deterministic pose. Then `vio-pose-tap --out pose-<run>.csv` and
`python3 harness/input_replayer.py <fixture>.feat`. The pose CSV (`t_unix,t_mono,qw..vz`)
feeds `analysis/vio-input-alignment.ipynb`. The estimator bench and calibration notes:
[docs/bench-estimator.md](../docs/bench-estimator.md).
