# Architecture

What runs on each rekon10 payload device, and what each piece is for. The coordinator (Pi
4B) holds the FC's serial link, the pod bus broker and the OAK; the campods (Pi Zero 2 W) and
the blackfly pod (Radxa Zero 3W) capture stills and take their capture intent from the
coordinator over the USB gadget network. The board is
[rekon10/central-hub.md](rekon10/central-hub.md); earlier design notes are in the private
fables repo, `Drones/coordinator/virtualization-study.md`.

## What runs on a device

**What runs on a device is `stacks/<role>/*.container` and nothing else.** A converge installs
exactly those units and the image pull reads `Image=` from them. This table says what each
one is for; the unit file is the authority for how it runs.

Units in the stack target (`<role>-stack.target`) are the collection payload, which `coord
start`/`stop` and a quiesce act on. The broker and pod-link are `WantedBy=multi-user.target`
and outside the target, so stopping collection leaves the device on the bus
([pod-bus.md](pod-bus.md), "The control plane is not the payload"). `can-pods` is outside it too,
and runs with `can-bridge.service`.

| Stack | Unit | In the target | What it is for | Doc |
|-------|------|---------------|----------------|-----|
| coordinator | `coordinator-mavlink` | yes | The FC link on `/dev/ttyAMA0`; writes the arm file, the FC's collect file, FC time and FC heartbeat files, `timesync.jsonl` and `vehicle.tlog`; sends the front-panel line to the FC as STATUSTEXT | [coordinator-mavlink.md](coordinator-mavlink.md) |
| coordinator | `oak-capture` | yes | OAK colour stills, both monos and the IMU | [oak-capture](../containers/oak-capture/README.md) |
| coordinator | `sh1106-display` | yes | Front-panel OLED on `/dev/i2c-1`, an echo of the pod bus | [sh1106-display](../containers/sh1106-display/README.md) |
| coordinator | `mochi-mqtt` | no | The pod bus broker | [pod-bus.md](pod-bus.md) |
| coordinator | `pod-link` | no | Publishes capture intent from the FC's collect file; reconciles this box's own state | [pod-bus.md](pod-bus.md) |
| coordinator | `can-pods` | no | Gives the P4 pods on `can0` their addresses and the time; runs while the CAN bridge is plugged in | [can-pods](../containers/can-pods/README.md) |
| campod | `campod-camera` | yes | B0310 stills, gated on the capture flag | [campod.md](campod.md) |
| campod | `campod-accel` | yes | Both ADXL345s into JSONL, gated on the same flag | [campod-camera](../containers/campod-camera/README.md) |
| campod | `pod-link` | no | Writes the capture flag from the bus; publishes the pod's status | [pod-bus.md](pod-bus.md) |
| blackfly | `blackfly-camera` | yes | FLIR Blackfly S stills, on the campod file contract | [blackfly.md](blackfly.md) |
| blackfly | `pod-link` | no | As on a campod, with no accelerometer | [pod-bus.md](pod-bus.md) |

The VIO tracker and estimator images were removed with VIO and are in the git history
([#313](https://github.com/symmatree/coordinator/issues/313)). Their design and bench docs
are [vio-integration.md](vio-integration.md), [bench-tracker.md](bench-tracker.md),
[bench-estimator.md](bench-estimator.md) and [ardupilot-vio.md](ardupilot-vio.md).

## Host vs container

The payload is containers; what needs low-level hardware or has to be up before the stack is
on the host, installed by `host/ansible` (role headers say what each does).

| Responsibility | Where |
|----------------|-------|
| Container runtime | **host**: podman, no daemon; systemd runs each quadlet unit as a service (`roles/podman-host`) |
| chrony and the PPS refclock | **host** (`roles/chrony`; [time-base.md](time-base.md)) |
| DS3234 setup and clock set at boot | **host**, coordinator (`roles/coordinator`: `coord-rtc-pps`, `coord-rtc-clock`) |
| PPS arrival record | **host** (`coord-pps-log`, `roles/coord-stack`) |
| USB gadget network: `br0` on the coordinator, `usb0` on a pod | **host** (`roles/coordinator-hardware`, `roles/campod-hardware`; [coordinator-network.md](coordinator-network.md)) |
| CAN bus to the P4 pods: `can0` from the USB bridge | **host**, coordinator (`can-bridge.service`, `roles/coordinator-hardware`) |
| WiFi | **host**, NetworkManager; `coord radio` |
| collectd | **host** (`roles/collectd-install`, `roles/metrics`) |
| Persistent journald, throttle record (`pi-throttle.timer`) | **host** (`roles/power-resilience`) |
| Device CLIs (`coord` and the rest of `device-sw/cli`) | **host**, `/usr/local/bin` (`roles/host-cli`) |

## Runtime paths (coordinator)

| Path | Contents |
|------|----------|
| `/opt/stacks/coordinator/` | Symlink to the checkout's `stacks/coordinator/`: the units, the target and `mochi-config.yaml` ([deployment-model.md](deployment-model.md)) |
| `/etc/containers/systemd/`, `/etc/systemd/system/coordinator-stack.target` | Copies of the units and the target, which is what systemd reads at boot |
| `/var/lib/coordinator/` | The `@data` subvolume ([power-loss-filesystem.md](power-loss-filesystem.md)) |
| `/var/lib/coordinator/ipc/` | Small files the units and host tools share: the arm file, the FC's collect file and `coord collect`'s requests, FC time and link, the panel line, OAK and RTC status. `/tmp` in `coordinator-mavlink`, `/ipc` in the other units |
| `/var/lib/coordinator/can/` | The addresses the P4 pods have been given, `/data` in `can-pods` |
| `/var/lib/coordinator/captures/` | Session output, `/captures` in the units |
| `/var/lib/coordinator/config/` | The VINS calibration seed `oak_d.yaml` (VIO); no unit mounts it |

A pod has `/var/lib/<role>/{config,captures}`, and shares the capture flag and status files
between its units through the host's `/tmp`, which is tmpfs.

### IPC volume

`/var/lib/coordinator/ipc/` is mounted at `/tmp` in `coordinator-mavlink` and at `/ipc` in
`oak-capture`, `pod-link`, `sh1106-display` and `can-pods`. The VIO processes' Unix sockets under `/tmp`
are in [vio-integration.md](vio-integration.md) (VIO, in no stack).

## Design principles

**The coordinator is a payload commanded by intent that reports its own readiness**, not a
passive pipe that reveals problems only in flight. Readiness is published per device on the
pod bus and shown on the front panel and in fleet-control.

**Control paths.** In-flight flight-mode and EKF-source changes are on the RC transmitter
through the FC: an on-vehicle panel is unreachable once airborne. The coordinator's in-flight
job is to report; the panel and the network API are for ground and lifecycle control, not
flight control.

**FC and coordinator run independently.** Each is useful without the other: the coordinator
for bench work and troubleshooting, the FC to fly. Powering one without the other is a normal
state, not an error. With the FC link absent the coordinator still runs, and the panel shows
`NO FC`.
