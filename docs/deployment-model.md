# Deployment & config model (coordinator + campods)

How on-disk state gets **deployed, updated, and maintained** on the coordinator (and the
campods) -- and, deliberately, how that is **not** a develop-on-the-box workflow. This is the
management-layer companion to [power-loss-filesystem.md](power-loss-filesystem.md) (the
substrate) and [architecture.md](architecture.md) (what runs).

**How the image itself is built is not here.** That lives with the code, in
[`dotfiles-symm/pi-image/PIPELINE.md`](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/PIPELINE.md)
-- the path from a git push to a card, which decisions belong to the image versus to
provisioning versus to ansible, and the traps in that build. This doc starts where that one
ends: the card is in the Pi, and now config has to get deployed and stay deployed.

## The appliance model, in three tiers

The device runs from an **image**, keeps **data**, and is **converged** by ansible. Each has one
owner, so there is never a question of where the source of truth is.

| Tier | Contents | How it changes | Source of truth |
|------|----------|----------------|-----------------|
| **Immutable image** ([#96](https://github.com/symmatree/coordinator/issues/96)) | OS + btrfs layout + Pi kernel/firmware, device tree, the initramfs, and the fleet-wide system facts (no swap, no scheduled maintenance, passwordless sudo). **Not** the container images ([#90](https://github.com/symmatree/coordinator/issues/90)) and **not** the checkout, which ansible creates. [What goes in and why](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/PIPELINE.md) | **rebuild + reflash** (versioned, per-role, CI) | git / CI |
| **Persisted data** (`@home`, `@data`) | captures, journald, operator scratch | written at runtime; survives a converge and a reboot; a reflash discards it (`host/ansible/reimage.yaml`) | the box |
| **Convergence** (ansible) | **two plays.** `provision.yaml` wires hardware and installs fixed plumbing, once per card; `deploy.yaml` is the checkout, config, stack definition and image pulls, and runs routinely | re-runnable; driven by fleet-control | git |

The test, from a prior session, is: **reflash a role image and the box is fully defined by
git + the image** -- clean box == git, the snowflake gone. The only thing on top is
runtime-written data, never hand-tuned config.

## Config is git-authoritative -- no on-box override

**The stack definition is podman quadlet units**: `stacks/<name>/*.container` plus a
`<name>-stack.target`. A deploy copies them into `/etc/containers/systemd/` and
`/etc/systemd/system/`, where podman's generator turns each unit into a `.service`. The runtime
choice and the measurements behind it are in
[#449](https://github.com/symmatree/coordinator/issues/449).

There is **no per-box config override and no hand-editing on the device.** The stack
definition lives in git, reaches the device through its checkout, and is the only source --
values included, inline in the units; there is no `.env`. A value you want different is
changed in git and redeployed -- not `nano`-ed on the box (that produces a snowflake the next
deploy reverts, which is the [#48](https://github.com/symmatree/coordinator/issues/48) drift
trap). A file whose whole purpose is to be copied and locally edited is the wrong shape for a
fleet nobody develops on interactively. The need behind "let me change something easily" is
**not** a config file -- see the two channels below.

## "Easy to change" is two channels, neither of which is a config file

1. **Runtime command + status (own track).** A few bits of intent and readiness --
   capture-before-arm vs armed-only, "capturing now?", an exposure-sweep *mode* you fly --
   belong on a **runtime channel**, not in a config file. That channel is the pod bus
   ([pod-bus.md](pod-bus.md)): capture intent from the FC's arm state, per-device desired
   state, and the status each device publishes. Tuning params (e.g. still max-exposure) are
   either exposed there or are a git value you redeploy -- not a live on-box edit.

2. **Cheap, reliable reflection of a merged git change (this doc).** *How* changes are made
   is git; the ask is only that **reflecting** a merged change onto the box be cheap and
   reliable. It decomposes:
   - **Text** (the quadlet units, the device CLIs) is a few KB. A deploy pulls the device's
     checkout and installs from it (Deploy mechanics, below). Replacing the checkout with a
     CI-built archive is [#341](https://github.com/symmatree/coordinator/issues/341).
   - **Images** are the real cost. With the bases pinned and factored
     ([containers/README.md](../containers/README.md)), an app update re-pulls only its own
     small layers. Baking images into the card image is
     [#90](https://github.com/symmatree/coordinator/issues/90).

## Provision and deploy are separate plays

`provision.yaml` runs once per card; `deploy.yaml` runs every time. The seam is whether
a thing is a property of the **device** or of a **commit**.

| | provision.yaml | deploy.yaml |
|---|---|---|
| apt | **nothing**, unless `-e dist_upgrade=true` (`roles/bootstrap`). Packages come from the image | **nothing** |
| `/usr` (a read-only subvolume) | opens the hatch (`roles/usr-rw`) | opens it too, for `roles/host-cli` |
| capture quiesce | none -- nothing is running yet | first, before anything else |
| hardware | udev, gadget link, bridge, I2C, masked gettys | -- |
| config | operator keys, podman, collectd's fixed plumbing, masked maintenance timers | checkout, CLIs, collectd config, chrony, the VINS calibration seed (VIO), stack units, image pulls |

**Neither play starts the stack, and neither reboots.** Deploy's quiesce stops the stack
and nothing in the play brings it back: `coord start`, or a power cycle, is the operator's.
A reboot inside a play would put the slowest, most stateful step in the middle of flash ->
provision -> deploy, where someone waits for a card to come back before the next play can
run. The udev rules, module loads and gadget link provision writes are applied by the next
boot, whenever the operator takes it: `POST /nodes/<name>/reboot`.

`site.yaml` is both, in order, for a fresh card. fleet-control runs `deploy.yaml` for
`POST /nodes/<name>/converge` and `site.yaml` for `POST /nodes/<name>/provision`
([containers/fleet-control/README.md](../containers/fleet-control/README.md)).

## Who can log in

A flashed card trusts one key, the fleet management key, so that the service can converge
it from first boot (dotfiles-symm#77). Provision's `roles/ssh-access` then writes the full
set -- operators and the fleet key -- from `device_authorized_keys` in
`group_vars/all.yml`, which is where to change it. The file is written whole rather than
appended to, so removing a key from the list removes it from the device.

## The `/usr` hatch

**This section is the only description of the hatch.** Playbooks, roles and the other docs
point here rather than restating it, because every change to the mechanics used to mean
editing seven files and leaving some of them wrong.

`/usr` is its own btrfs subvolume, mounted `ro`. That suits a device that runs off the
avionics 5 V rail, where every shutdown is a yank: an unwritable `/usr` cannot be corrupted
mid-cut. Installing files is the exception, so `roles/usr-rw` remounts it `rw` for the rest
of the play. It is its own role because provision and deploy both need it, and ansible tasks
do not cross playbooks.

Two measured facts, both from the coordinator during bring-up:

- A `dpkg` unpack against a read-only `/usr` fails **partway through**, leaving packages
  half-installed (`iHR`). Not a clean refusal to recover from, so the remount comes first.
- `mount -o remount,ro /usr` **cannot succeed on a running system** -- "mount point is busy",
  exit 32.

So after a converge, `/usr` stays writable until the next boot. That is not a problem to
solve: a box running with a writable `/usr` is working as designed, and the next boot --
whenever the operator wants one -- restores `ro`. Neither play reboots, so after either one
`/usr` stays writable until the operator takes a boot.

Who writes under `/usr`: in provision, `roles/collectd-install` (its DataDir helper in
`/usr/local/bin`), `roles/campod-hardware` on the blackfly (`/usr/local/sbin/blackfly-gadget`)
and `roles/bootstrap` when `dist_upgrade` is set; in deploy, `roles/host-cli` (the device CLIs
in `/usr/local/bin`).

## Deploy mechanics ([#48](https://github.com/symmatree/coordinator/issues/48))

- **What is a symlink and what is a copy.** `/opt/stacks/<name>` is a **symlink** to
  `<checkout>/stacks/<name>`, so the stack definition the device reads is the repo's by
  construction and `coord`'s `/opt/stacks/*` glob resolves through it. Everything read before
  `/home` is mounted, or needed when the checkout is gone, is a **copy**: the quadlet units and
  the stack target in `/etc/containers/systemd` ([#462](https://github.com/symmatree/coordinator/pull/462)
  -- a symlink there made the generator silently produce nothing on a cold boot) and the tools in
  `/usr/local/bin` ([#463](https://github.com/symmatree/coordinator/pull/463)). Replacing the
  checkout with an archive is [#341](https://github.com/symmatree/coordinator/issues/341).
- **A device reports its own version without a repository to ask.** `coord-version` emits a
  `device_sw` unit from `/etc/fleet-device-sw`, the same arrangement the disk image has in
  `/etc/fleet-image`, so a device that stops carrying a checkout still says what it runs.
- **What a device installs is a directory, not a list.** `device-sw/cli/` holds exactly that
  and nothing else; `roles/host-cli` copies every file in it and `packaging/build-device-sw`
  puts the same directory in the archive. Neither names a tool, so neither can disagree with
  the other or go stale. Tests, the README and ground-side tools live outside it -- see
  `device-sw/README.md`.
- **The OS upgrade is not part of a deploy.** In the appliance model the OS version is a
  property of the image (#96), upgraded by reflash. The in-place alternative is provision with
  **`-e dist_upgrade=true`** (`roles/bootstrap`), off by default; it does not reboot, and a new
  kernel or firmware needs one.

## The GPU/CPU memory split, and why it is 32 on a campod

A Raspberry Pi hands part of its RAM to the VideoCore before Linux starts, and what
is left is all the kernel ever sees. On a campod the firmware default was never a
choice: there is no `gpu_mem` line in a stock `config.txt`, and the default for a
board under 1 GB is 64 MiB. Against a 512 MiB part that is 64 MiB the kernel never
counts, on a device with no display, no `vc4-kms-v3d`, `drm` blacklisted, no cards
in `/sys/class/drm` and "no soundcards" in `/proc/asound`.

**It is `gpu_mem=32`, and the value below that is unavailable rather than merely
tight.** Measured on `campod-se` 2026-10-08, one variable at a time, from image
`campod-pi-20261008.img`:

| `gpu_mem` set | `vcgencmd get_mem gpu` | firmware | VCHI | ISP nodes | camera |
|---|---|---|---|---|---|
| 16 | `gpu=16M` | `start_cd` | fails `-22` | absent | `rpicam` refuses |
| 17 | `gpu=16M` | `start_cd` | fails `-22` | absent | `rpicam` refuses |
| 24 | `gpu=16M` | `start_cd` | fails `-22` | absent | `rpicam` refuses |
| **32** | **`gpu=32M`** | **full** | **ok** | **`video13`-`16`** | **enumerates 4608x2592** |
| 64 (default) | `gpu=64M` | full | ok | present | works |

`MemTotal` moves 424,728 -> 457,432 kB, so **31.9 MiB returns to the ARM**. For
scale, the only reclaimable memory on a capturing campod is ~162 MiB of page cache
plus ~29 MiB free; anonymous memory, unreclaimable slab and the `dma_buf`-held part
of the CMA region cannot be reclaimed under any pressure (#434).

### Two things the Raspberry Pi documentation does not say

**The firmware rounds `gpu_mem` down to a multiple of 16.** 17 and 24 both report
`gpu=16M`. The documentation presents the cut-down firmware as selected by the
exact value 16 -- "The only way to enable the cut-down firmware is to specify
`gpu_mem=16`" -- and in practice anything that rounds to 16 selects it. No
granularity is published and `start.elf` is closed, so this is measurement rather
than citation.

**The cut-down firmware takes the camera with it.** Its own description is
"removes support for hardware blocks such as codecs and 3D as well as debug
logging support" -- an open list, and the ISP is in it. Under `start_cd`:

```
vc_sm_cma_vchi_init: failed to open VCHI service (-22)
[vc_sm_connected_init]: failed to initialize shared memory service
bcm2835_mmal_vchiq: Failed to open VCHI service connection (status=-22)
```

`bcm2835_isp` then creates no device nodes -- `/dev/video13..16` are simply absent
-- and libcamera's Raspberry Pi `vc4` pipeline drives the ISP through exactly that
path. The sensor and Unicam are unaffected throughout: `imx708` probes and reads
module ID `0x0302` over I2C, and `/dev/video0`, `/dev/video1` and `/dev/media0`
exist. That combination is what makes the failure confusing -- it presents as a
camera that will not start, names nothing about memory, and leaves every part you
would check first looking healthy.

`rpicam-hello` reports `ERROR: rpicam-apps currently only supports the Raspberry Pi
platforms` on a Raspberry Pi, which is the same cause wearing a misleading message.

### The consequence for anyone changing this

The 16 MiB that only the cut-down firmware offers is not available to this fleet at
any price, so 32 is the floor rather than a compromise. The check on any change
here is #316's and it is the only one that matters: **capture works at full sensor
resolution.** A value that is too small, or a missing firmware component, fails
inside libcamera's allocation and surfaces as a camera that will not start -- not
as an out-of-memory message, and not as anything a boot log flags.

`config.txt` is an ordinary file on a mounted FAT partition, so a candidate value
can be tried on a booted device and backed out with one edit and a reboot. It does
not need a reflash to test, which is how the table above was produced.

## What a campod costs before anything is converged

The state a freshly flashed card is in exists only until the first converge, so it
is worth having written down. `campod-se`, `campod-pi-20261008.img` with
`gpu_mem=32`, booted and never converged -- no containers, no collectd, no
`coord`, no gadget network, WiFi up from the cloud-init seed:

| | |
|---|---|
| `MemTotal` | 457,432 kB (446.7 MiB) |
| `MemFree` | 217,028 kB |
| `MemAvailable` | **312,176 kB (305.1 MiB)** |
| `Cached` | 134,556 kB |
| `AnonPages` | **24,736 kB (24.2 MiB)** |
| `Mapped` | 37,612 kB |
| `Slab` | 38,104 kB, of which `SUnreclaim` **24,948 kB** |
| `KernelStack` / `PageTables` | 2,328 / 1,696 kB |
| `CmaFree` of `CmaTotal` | 126,644 of 131,072 kB |
| userspace RSS, summed | 143.6 MiB across 138 processes |
| loaded modules | 41, 5.02 MiB |

**The bare OS holds about 49 MiB that cannot be reclaimed** -- 24.2 MiB of
anonymous memory plus 24.4 MiB of unreclaimable slab -- and both figures are
unchanged at `gpu_mem=16`, so they are a property of the OS rather than of the
split. `CmaFree` sitting at 126.6 of 131.1 MiB is simply the camera not having
started; the region fills with movable pages under load and that number stops
meaning anything (#434).

### What it says about where the footprint is

Set against the same pod converged and capturing (#434): 97.1 MiB of anon and
30.4 MiB of unreclaimable slab. So **the OS accounts for roughly a quarter of the
unreclaimable anonymous memory and the payload stack for the other three
quarters.** For comparison, `dockerd` and `containerd` together held 41.3 MiB of
anon -- more than the entire bare OS -- which is the measurement behind
[#449](https://github.com/symmatree/coordinator/issues/449).

That ordering is the useful part: shrinking the base system is a real but bounded
win, because the base system is not where the memory goes.

## Boot without a network

A normal power-up needs **no network and no `coord pull`**. The images are already in the
podman store from the last deploy and every unit carries `Pull=never`; the enabled
`<role>-stack.target` starts the collection units at boot; the config is already on disk.
`coord stop` is `systemctl stop` on the target, which leaves it enabled, so a power bounce
brings the stack back. The only network-touching paths are a deploy and a deliberate `coord
pull`, never the boot path.

## Image pull cost

Why an app change re-pulls only its own layers -- digest-pinned bases, the heavy content
factored into base images, Renovate keeping the pins fresh -- is
[containers/README.md](../containers/README.md); the measurement behind it is
[#145](https://github.com/symmatree/coordinator/issues/145).

## `/opt/stacks`

The `/opt/stacks/<name>` path follows the
[OpenMower](https://github.com/symmatree/fables/blob/main/OpenMower/openmower-os-stack.md)
edge-stack convention. Dockge, the compose web UI that goes with it there, is not used
([#13](https://github.com/symmatree/coordinator/issues/13)): a web authoring surface is a third
writer alongside git and the box, the [#48](https://github.com/symmatree/coordinator/issues/48)
drift.

## Related

- [power-loss-filesystem.md](power-loss-filesystem.md) -- the storage substrate this rides on
- [architecture.md](architecture.md) -- what runs, host-vs-container split, runtime paths
- [host-setup.md](host-setup.md) / [host/README.md](../host/README.md) -- the coordinator's setup and the playbooks' roles
- [fleet-bringup.md](fleet-bringup.md) -- the order across devices for fresh cards
- [`dotfiles-symm/pi-image/PIPELINE.md`](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/PIPELINE.md)
  -- how the image is built, and the image/provisioning/ansible layer split
