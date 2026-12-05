# Flight platform: handoff

For whoever holds the flight-platform role next.

## The role

**Seth's statement of it:** you are responsible for the safe and effective configuration and
monitoring of the software on the flight vehicle -- the FC, the coordinator and the campod
stacks -- and how they interact. You should know the problems, opportunities and goals for
those stacks and help him identify and prioritize them. Your primary work is alongside him in
the day-to-day execution of that work.

Concretely, that is:

- **The FC's configuration.** `ardupilot/inputs/*.param` and their rationale; applying and
  round-tripping through `ardupilot/rekon10-methodi.param`; reading ArduPilot's source for what
  a parameter or mode actually does.
- **The coordinator and campod stacks.** `stacks/`, `containers/` for what runs on a device,
  `host/ansible` for how a device is converged, `device-sw/cli/` for the device-side CLIs.
- **How they interact.** The pod bus, the arm file and capture intent, the time base (RTC,
  PPS, chrony), the FC link through `coordinator-mavlink`, collection of a flight.
- **Watching them run.** Bench cycles and flights: what each device reports, whether it is
  ready, what came back, and what that says about the next run.

A role is a lane of knowledge, not a set of files (`dotfiles-symm/agents/workspace.md`).
Neighbouring lanes, for handing off anything substantial in them: flight-hardware (physical
and electrical: pads, wiring, boards, mounting), flight-analysis (findings from what the
vehicle recorded), ground-platform (fleet-control and the cluster side). The boundary is what
happens on the device, not the directory: a fix to device behaviour belongs here even when
the line is in fleet-control's TypeScript.

## What we are trying to do

The deliverable is **sharp aerial stills and a usable vibration record**, recovered off the
vehicle after a flight. Two properties rank above features:

1. **Collection lands on disk.** The vehicle dies by power pull; graceful shutdown is not a
   requirement. "Did we lose data" outranks "was the stop tidy".
2. **The fleet stays updatable.** A device that cannot be converged cannot be fixed.

VIO is out (#313). The stills problem is open topics in
[analysis/image-quality-experiments.md](../../analysis/image-quality-experiments.md).

## Where things stand (2026-12-05)

**The vehicle (12-05):** coordinator and four campods, all reflashed on 12-04 from the
12-02 images; no OAK; SH1106 off. Seth is reprinting the campod mounts, so the next flight
carries the southern pair only, and the bench cycle runs on campod-se and campod-sw
(`CAMPODS` in `harness/bench_cycle.py`, coordinator#856; put the other two back when their
mounts are). campod-nw's camera is unmounted (flaky cable). The mounts are the open problem:
stress and wiggle on solder joints and ribbon cables. Whether an OAK goes back aboard depends
on them. blackfly is on Seth's desk, reflashed, off the bus.

**The coordinator's card was replaced on 12-05.** The first reflashed card went read-only
minutes into a boot: btrfs counted 242 write I/O errors on `mmcblk0p2` and no read or
corruption errors; `get_throttled` was `0x0`; the card reported "SD32G", manfid 0x27, 11/2021.
It then did not come back from a reboot. Seth threw it out. The new card is larger (58 GB
free) and was provisioned and rebooted on 12-05.

**The bench cycle passed on the southern pair** (`bench-20261205-south`, 12-05): converge
from `eba2c4b`, reboot, radios closed, se ready at 88 s and sw at 122 s, 248 frames from
each in the 240 s window, collected. Their pairing has not been computed yet. The run before
the reflash (`bench-20261202-radio-closed-2`, 17 min): three cameras paired at a median
25-33 us, max about 60 us; 0 accel samples dropped; 0 chip writes. That median sits inside
`rpi.sync`'s default 50 us `min_adjustment` deadband (coordinator#824 has the client rule).
What got the cycle there:
- campod-se is the sync leader (#793); the cycle skips a campod that detected nothing.
- fleet-control reaches the campods through the coordinator over the gadget link (`via` in
  tiles `fleet-control/inventory.json`, #800, tiles#999). A converge opens a `via` pod's
  radio first; the cycle closes them after the reboot and waits for `radio: closed` (#808).
  Closing never worked before #810 (pod-link sent `Properties.Set` as `ssb`). Radios stay
  closed after a cycle: NetworkManager keeps the setting, the broker does not.
- Collect runs at about 4.5 MB/s per pod, three at once, through the coordinator, with or
  without pod WiFi. That is probably the coordinator's own link; Seth is considering Ethernet.
- campod-accel fsyncs every 10 s while writing, at disarm and at close (#795), with a 4096-batch
  pool (#799). At 256 the pool ran out at every fsync; at 4096, 0 drops in three runs.

**Time:**
- coord-rtc corrects the chip from the FC only when |chip - FC| > 1 s + 0.002 x FC uptime
  (#806; the router now writes the FC's uptime into the time file). Seth's requirement: agree
  with the FC to the second, do not follow its crystal. Every write is a journal line, and
  `analysis/time-sync.ipynb` tabulates them per session (#807).
- At the old 0.1 s threshold the chip was rewritten 10 and 14 times in the two bench runs
  whose camera sync went bad (median 243-366 us) and 0 times in the good ones. Correlation,
  four runs; sync has been good in every run since #806.
- This FC (fitted 2026-11-23) runs +1684 ppm against GPS (fc-log-34) and +1772 against the
  pulse; the previous board ran -148 to -329 ppm against GPS. `AP_RTC::set_utc_usec` (read at
  `Copter-4.7.3`) takes GPS time only while disarmed and only if it moves the offset forward,
  so a fast oscillator sets the FC's UTC once at first fix and then drifts. `docs/time-base.md`
  has it (coordinator#852).
- The DS3234 lost 41 s across the 12-01 power-off (backup supply: flight-hardware's).
- Unexplained: on the 12-01 morning boot the feed's chip writes landed +160 ms late from 714 s
  to 1106 s of uptime, steady to a millisecond, then went back to +0.4 ms. Nothing in the
  journal lines up with either edge.

**pod-link reports the card's read/write rate and load** (`card_read_bytes_per_s`, ...,
#803), so a stop's settle should be visible from `GET /pods`. Not yet watched across a stop.

**FC configuration on the FC** (export #792): `LOG_DISARMED` 3, `LOG_REPLAY` 0 (one log per
flight), `GPS1_POS_Z` -0.225, the `MAV3` stream rates, roll/pitch autotune of 11-29, SC =
AutoTune, the TFS20-L rangefinder (off the vehicle, so arming fails "Rangefinder 1: Not
Detected" until it is fitted). Mission Planner over ELRS rewrites the `MAV3` rates.

**Packages come from the image; no play runs apt** (coordinator#822, dotfiles-symm#122).
`build-image.sh` runs `apt-get full-upgrade` at build and masks the maintenance timers. Seth
updates a device in place by hand when he wants to: stop the stack, remount `/usr` rw, apt
(dotfiles-symm `pi-image/README.md`).

**Image bases** (dotfiles-symm#124, #125): Raspberry Pi OS Lite 2026-12-02 (kernel 6.18.65)
and Armbian 26.11.3 (vendor 6.1.172). The Armbian vendor kernel builds IMX708 in. Armbian's
archive keeps only the current release, so its pin stops resolving at their next release
(that is what broke the 26.8.1 build). A reimage is a physical reflash with `Flash-Card.ps1`
(fleet-control has no reimage; the tryboot flasher never booted), then
`docs/fleet-bringup.md`. A reflash wipes the card's sessions.

**A fresh campod cannot be provisioned through the roster** (coordinator#855). The roster
reaches campods through the coordinator's gadget link, which a fresh card does not have until
it is provisioned and rebooted. On 12-04 the campods were switched to their WiFi names for
the provision (tiles#1015) and back (tiles#1017). Two more things a fresh card does:
- A reboot request to a pod that is not on the bus is dropped while fleet-control answers
  "requested over the pod bus" (coordinator#857). Reboot a fresh pod over ssh.
- Every reflashed card has new ssh host keys; `ssh-keygen -R <name>.local.symmatree.com`
  before connecting by hand. fleet-control does not check host keys.

**Watching the pods in flight: the mLRS panel line.** The coordinator sends one line to the
FC as STATUSTEXT on change and every 30 s, and the FC forwards it down mLRS; fleet-control's
`GET /fc/status` shows it (the ground's mLRS log, free). `SE`, `SW` upper case: camera synced
and settled AND chrony on the PPS (`containers/sh1106-display/README.md` has the format).
With no OAK the coordinator never reports ready, so the leading mark stays at `<*` and `co`
stays lower case; Seth reads that as expected and takes off. Seth's ruling (12-05): do not
fold more into composite decision rules; a composite hides what he already knows. The bus
over WiFi (`GET /pods`, free; never `GET /status`) is the second channel: the coordinator's
radio stays open.

**A Radxa Zero 3W as a campod** is coordinator#824: Pi Zero 2 Ws cannot be bought. It follows
campod-se's `rpi.sync` multicast as a client; the protocol and client rule, read from
Raspberry Pi's `sync.cpp`, are in the issue. blackfly is the bench unit: a B0310 on its CSI
ribbon beside the FLIR, `rampod-imx708` in its overlays. The first device check after its
reflash is whether the IMX708 probes and the camera media graph comes up (a device read: ask
first).

**The docs in this lane were brought up to the tree on 12-02** (coordinator#813-#819).
The VIO-only docs (`vio-*`, `ardupilot-vio`, `bench-*`, `calibration.md`) were left as they
are and still describe compose and `coord start vio-*`; coordinator#313 keeps them until
the upgrade/replace/abandon call.

**Open, not decided:** coordinator#801 (run the fleet over the bus); IMU temperature
calibration (described to Seth on 12-01); the FC's old logs left on its card.

## What must not be dropped

**A running device is configure, power, collect.** On a 417 MiB Zero, observation is the
load: the docker CLI faults in ~71 MiB, and `docker ps` measured 2.1-22.0 s with capture
running against 136-223 ms without. A command returning is not evidence it was harmless; the
cost is page cache and outlives the call. The procedure is `AGENTS.md`, "Touching the
devices".

**`GET /status` quiesces every node; `GET /pods` costs nothing.** Every fleet-control command
to a device quiesces it first, listings included. Read state off the bus.

**The card fills at about 5 GB/hour and nothing caps it.** A full card presents as a pod that
cannot capture and stops answering. Read `data_free_bytes` before theorising.

**collectd answers most questions about a past boot.** `/var/log/collectd/<boot-id>/<node>/`,
7 s raw counters, kept until the boot's session is deleted (it rides in the session bundle),
written with nobody touching the device.

**chrony's reference is the RTC chip, never UTC.** A UTC reference drifts from the pulse at
the chip's 2 ppm until chrony discards every pulse, silently, after about two days.
[docs/time-base.md](../../docs/time-base.md) has the reasoning; `should_set_chip` in
`device-sw/cli/coord-rtc` has the rule.

**Do not write the chip's time registers while anything uses the tick.** The write re-phases
the 1 Hz the campods time capture from. The gate is the arm file, the same value the pods
act on. `harness/set_rtc.py` stops the coordinator first.

**Commands to a device quiesce as root, and `pkill` returns before the process is gone** (1.1
s for the accel, 19.0 s for the camera after the command returned). Anything that does not
wait races the stop it asked for.

**The Zeros have no RTC.** Timestamps from two boots cannot be ordered against each other; use
an off-box clock for anything crossing a reboot.

**Read ArduPilot's source, at the FC's tag.** `~/ardupilot`, checked out at the tag matching
the FC (`Copter-4.7.3` now). Every FC failure in this repo's history was us violating its
protocol; `AP_Logger_MAVLinkLogTransfer.cpp` answers the log-transfer questions, and
`MAVProxy/modules/mavproxy_log.py` is the shape of a download that works.

## How to work here

These are specific to the vehicle; `conduct.md` and `AGENTS.md` carry the general rules.

**A found sample is not data.** A controlled run states before it starts what was fixed: same
code, known starting condition, one variable, nothing touched in between. Seven found boots
gave a 60-260 s settle spread; three controlled ones gave 70-130.

**Measure by reading what the device wrote, not by watching it.** Sidecar `monotonic_ns`, the
accel stream's `boot_ns` and collectd are all time-since-boot and free. Power cycle, hands
off, stop, collect, compute.

**Look at the artifact.** Open frames before reporting capture; a file count is not imagery.

**When something is missing, check whether it was ever produced** before explaining how it was
lost.

**No in-flight detection.** Watchers, health checks and failsafes on the payload are almost
always the wrong fix here: nothing can safely watch a capturing pod, and the operator is
standing there.

**Do not turn a property of the system into an invariant the tooling enforces.** A writable
`/usr` or a stopped stack are states Seth may want; the playbook states them, he decides.

**FC changes are a fragment PR, then apply, then export.** `python3 ardupilot/verify.py` shows
what the FC does not yet carry. A fragment comment says what the value does and why, and points
at the document it came from when there is one.
