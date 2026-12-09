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

## Where things stand (2026-12-08)

**The vehicle:** coordinator and four campods, cameras on all four (B0310s), campod-se the sync
leader; no OAK; SH1106 off. The campod mounts were reprinted and all four are back; one ZIF
socket (campod-nw's) is suspect but its camera has probed on every boot since. The mounts are
the open hardware problem (stress and wiggle on solder joints and ribbons), and whether an
OAK flies again depends on them. The coordinator is on a new, larger card since 12-05 (the
first reflashed card went read-only with 242 btrfs write I/O errors, not throttled; Seth threw
it out). The 12-06 flight ran the converge from `269e9e1`. The coordinator, se, ne and nw now run `cd51be6`
(12-08 bench); campod-sw last converged at `179ee85` and the bench cycle leaves it out until its
ribbon is reseated (coordinator#902) -- put it back in `CAMPODS` then.

**First flight without a crash in a while:** `2026-12-05-rotation-canopy` (southern pair,
fc-log-37; Seth's description of the regimes is its `NOTES.md`). Collected. campod-sw never
paired with se in it: the pods' clocks moved after the cameras had synced (they slewed toward
the coordinator's 61 s wrong time, then two `makestep`s I ran 4 s apart), and the libcamera
sync kept stale state across the steps. Fixed below; the record is coordinator#862.

**`2026-12-06-four-no-cap`, all four cameras mounted** (fc-log-1, very windy; Seth's
`NOTES.md`). Loiter from arm to Land, no RTL (mLRS tlog and the FC log agree). campod-sw shot no
stills: its CSI frontend timed out 5 s after the camera started, before takeoff, with the sensor
answering on I2C -- the same signature as campod-nw on 12-01; Seth is checking it physically
(it is not the pod in the new housing). Collected, with two lessons below (the coordinator
session, the PPS journal). ne and nw map to FC time; se and sw do not, because their
`pps.log` was deleted on the device before collection (coordinator#889, fixed). Wind response
is `derived/wind-response-fc-log-1.{ipynb,pdf,json}` (coordinator#895).

**Bench cycles since the flight:**
- `bench-20261207-clock-stamp`: failed at the ready wait -- campod-sw's camera probed but sent no
  frame in 900 s, the four-no-cap symptom.
- `bench-20261207-no-sw` (without sw): passed. Every node still booted from systemd's built-in
  epoch: PID 1 reads the saved clock before `/var` (its own subvolume) is mounted, so
  coordinator#890/#891 never took effect; replaced by coordinator#906. Clients paired in one packet
  with the leader's estimate right from the start.
- `bench-20261208-leader-restart`: passed (23 min, deploy 12 of them). The leader restarted its
  sync at its first frame (coordinator#907); its first sent estimate was within 10 us of its
  measured interval; ne and nw paired in one packet and held within 57 us of se. It restarted a
  second time on a 34 us wobble when chrony selected the PPS, because the trigger compared with
  the programmed 1 s instead of the 999.978 ms the sensor reports -- coordinator#912. Its
  leader's intervals were 1000.0 ms from the start, so the bad-start case #907 is for was not
  exercised.

**Landed for the payload since that flight** (the devices flew the converge from `269e9e1`):
- coordinator#872: after a clock set, campod-camera counts settled from the restarted sync
  session.
- coordinator#890, #891, #906: `coord-clock-stamp.service` (roles/chrony) touches
  `/etc/coord/clock-stamp` once per boot after chrony syncs, and `/usr/lib/clock-epoch` links to
  it, so PID 1 starts the next boot from it instead of systemd's built-in epoch;
  `docs/time-base.md`, "The clock at boot". The check is the second boot after a converge: "System
  time advanced to timestamp on /usr/lib/clock-epoch" in the journal.
- coordinator#907, #912: the sync leader restarts its sync session whenever its frame interval
  comes back to the frame duration the camera reports (its start included), so the frame-period
  estimate it sends clients is seeded from steady intervals (coordinator#880).
- coordinator#902: the bench cycle runs without campod-sw.
- coordinator#853: a dependency bump in oak-capture's Dockerfile (no OAK fitted).
- FC: `RC10_OPTION` 16 (SC is Auto, coordinator#894) and the BATT2 fit to the PM02D
  (coordinator#883), applied 2026-12-07 with `coord fc-params push`; export coordinator#900.
- Not on the device: the flight-analysis runner now lives in coordinator `analysis/runner.py`
  and runs one named flight (#886), and skips a pod with no FC map rather than failing (#888).

**Fixed on 12-05/06, on the devices:**
- chrony steps any offset over 1 s at any time (`makestep 1 -1`), and the chip refclock has
  `maxdispersion 0.1`, so a `coord-rtc` chip correction no longer leaves the coordinator off
  the PPS for minutes (coordinator#865, from #860). Read in chrony 4.6.1: a poll straddling the
  jump poisons the filter's variance average that gates the locked PPS.
- The campods ignore libcamera's SyncReady and SyncTimer value: SyncReady is a countdown to a
  shared start frame, not alignment, and was wrong in both directions (coordinator#869, Seth's
  ruling). `ready` is warm and `sync_settled`.
- The capture restarts the camera sync when the wall clock is set: a `timerfd` with
  `TFD_TIMER_CANCEL_ON_SET`, then `SyncMode` off and on (sync.cpp's documented restart;
  coordinator#871). Verified on campod-sw: two sets, two restarts, the IPA applying both.
- The bench cycle runs all four pods again (coordinator#867) and reboots the coordinator last
  (coordinator#873); with it first, campod-nw's reboot 502'd once the coordinator was going
  down. The four-pod cycle passed on 12-06 (`bench-20261206-four-pods-2`).

**Open, with an owner here:**
- **coordinator#880 (slow camera-sync convergence): explained and fixed, close after the next
  cycle** shows one leader restart and pairing in one packet. Measured on the issue: clients line
  up on `leader frame + k * frameDuration`, the leader's estimate seeded from its first intervals
  (918.6 and 974.9 ms on `bench-20261206-four-pods-2`) and averaged over up to 99 frames; a
  client's true offset is `correction - k * (measured interval - sent estimate)`, matched to the
  frames within microseconds. The bad-start case cannot be produced on demand.
- **coordinator#889 (PPS journal lost before collection): close when the next cycle's bundles
  show** "System time advanced to timestamp on /usr/lib/clock-epoch". That shows the mechanism
  runs, not that the cleanup can no longer bite: it only runs at the store's 64M cap, and a
  16-minute bench most likely never reaches a rotation (Seth's point, agreed).
- coordinator#430 (coordinator-mavlink writes bad bytes into `vehicle.tlog`): next on the
  device side; the coordinator reported `bad_data 5` on the bus on 12-07.
- coordinator#863: fleet-control's top-level `ready` is the camera's only; read the pod's own
  `raw.ready`.
- coordinator#857: a reboot to a pod that is not on the bus is dropped and reported as sent.
- coordinator#855: a fresh campod cannot be provisioned through the `via` roster (tiles#1015
  and #1017 swapped it by hand on 12-04).
- coordinator#859: the ground collect cannot reach the mLRS tlogs (`mlrs/` on the share);
  copy by hand into `ground/` meanwhile.
- coordinator#824: a Radxa Zero 3W as a campod. blackfly is the bench unit, on Seth's desk:
  a Camera Module 3 (IMX708) is probed and the rkisp media graph is up; `v4l-utils` is
  installed by hand (not in the image yet); a raw stream started but no frame arrived in 30 s,
  and the driver logs `invalid GPIO` for a `reset` GPIO the overlay does not define. The
  overlay also has no focus-motor node.

- Filed for someday (Seth's ideas, options not decided): coordinator#913, an integration test of
  the payload stack (a test Zero, the bench stack, or a two-Zero-and-coordinator test stack with
  his spare FC); coordinator#914, keeping the FC link up during a bench cycle (override only the
  armed signal, or SITL).
- coordinator#919: close a campod's radio by default, never from the flashed image (a pod whose
  gadget path is not up is then unreachable short of a reflash or a dismount for serial), only
  once the gadget path is established; Seth wants a cold start and close-then-open rounds first.
  The bus control is built (#511, closed).
- With Seth: where coordinator#538's still-true camera sync record belongs in docs.

**Image changes collected, not yet built** (Seth: batch them, no rebuild each): `v4l-utils` in
the blackfly image; a `dw9807` focus node in `rampod-imx708.dtso` if the CM3 autofocus module
stays; possibly `reset-gpios` for the IMX708 node.

**Image bases** (dotfiles-symm#122, #124, #125): packages come from the image, which runs
`apt-get full-upgrade` at build; no play runs apt. Raspberry Pi OS Lite 2026-12-02, Armbian
26.11.3 (vendor 6.1.172, IMX708 built in). Armbian's archive keeps only the current release,
so its pin breaks at their next release. A reimage is a physical reflash (`Flash-Card.ps1`),
then `docs/fleet-bringup.md`.

**FC configuration on the FC** (export coordinator#900, 2026-12-07): `LOG_DISARMED` 3,
`LOG_REPLAY` 0, `GPS1_POS_Z` -0.225, roll/pitch autotune of 11-29, SC = Auto (the stored
mission), BATT2 fitted to the PM02D, the TFS20-L rangefinder (arming fails
"Rangefinder 1: Not Detected" until fitted). The FC's dataflash logs were erased on 12-05
after fc-log-37 was collected (pymavlink `LOG_ERASE` from the coordinator-mavlink image with
the stack stopped). This FC's UTC runs +1684 ppm and only moves forward while disarmed
(`AP_RTC::set_utc_usec` at `Copter-4.7.3`; `docs/time-base.md`, coordinator#852).

**Watching a flight:** the coordinator's panel line arrives over mLRS as STATUSTEXT and
`GET /fc/status` shows it (free). `SE SW NE NW` upper case is camera settled and chrony on the
PPS. With no OAK the mark stays `<*` and `co` lower case; Seth arms when he chooses. Seth's
ruling: no more composite decision rules. `GET /pods` (free) is the second channel; read each
pod's `raw.ready`, not fleet-control's top-level field.

**Open, not decided:** coordinator#801 (run the fleet over the bus); IMU temperature
calibration; coordinator#313 (VIO docs left as they are).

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

**The Zeros have no RTC.** A boot starts from the time its predecessor synchronised
(`coord-clock-stamp`), which orders boots but is not a clock: timestamps before chrony's step
say nothing about when they were written. Use an off-box clock for anything crossing a reboot.

**Every boot ends in a power pull, so journald renames each boot's last file `.journal~`** at
the next start, and its size cap orders those by their clock stamp. With every boot on one
epoch that order was random, and on 12-06 the pps namespace deleted the flight's records before
collection (coordinator#889). The saved clock fixes the order; the pps store still fills, at
about 20-25 MB per powered day against its 64M, oldest first.

**Pick the coordinator's session by its boot, not its size.** `GET /nodes/coordinator/sessions`
lists sizes and UTC `last_activity_utc` only; an overnight session is the biggest. The flight's
is the one whose last activity is just after the disarm. On 12-06 the wrong one (`8be1d2af`)
was collected first and time-sync paired nothing.

**Read ArduPilot's source, at the FC's tag.** `~/ardupilot`, checked out at the tag matching
the FC (`Copter-4.7.3` now). Every FC failure in this repo's history was us violating its
protocol; `AP_Logger_MAVLinkLogTransfer.cpp` answers the log-transfer questions, and
`MAVProxy/modules/mavproxy_log.py` is the shape of a download that works.

**Flight data is read where the runner puts it.** The flight-analysis runner extracts the
bundles into the flight's `captures/<node>/<session>/` and writes `derived/` (time-sync and the
rest); it is coordinator `analysis/runner.py`, owned by flight-analysis. No analysis of a flight
before its collect is complete and the runner has run on it. Never untar a bundle into scratch:
it leaves no record and the next agent repeats it.
History of anything on the cluster is in Loki, through Grafana, not `kubectl logs`.

**`date -s` reads local time.** On 12-06 `sudo date -s "<UTC string>"` set campod-sw 5 h
forward. Use `date -u -s`. Files written in a future-dated moment make the bench cycle's
session pick (latest activity) choose that junk session.

**A reflashed card has new ssh host keys**; `ssh-keygen -R <name>` before a manual ssh.
fleet-control does not check host keys.

**The bench cycle's stages run in fleet-control's image.** After a `harness/` merge, wait for
`GET /build` to show the merge and `current: true` before submitting `bench-simflight`.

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

**Dig into a tactical bug myself, from the standard data, with Seth.** Use the notebooks'
`derived/` for what they report (the time base above all) and `captures/` for the rest. Hand
another role only a new standing need, and never put words in Seth's mouth when asking.

**Source reading is not a finding.** On camera sync, four conclusions read from libcamera's
source were stated and withdrawn in one day (coordinator#880 lists them). State what was read
as a reading, measure before concluding, and record the measurement on the issue.

**A query window is not the data's extent.** Report the window you asked for as yours.

## Done, and worth keeping

- 2026-12-05-rotation-canopy: the first flight without a crash in a while, collected whole.
- The four-pod bench cycle passing end to end on 12-06, coordinator last.
- The camera-sync restart on a clock set, seen working on hardware (two sets, two restarts).
- The chrony PPS-lock behaviour after a chip correction, found in chrony's source and fixed
  (coordinator#865).
- The PPS journal lost before collection, traced on the devices and in systemd's source to the
  boot clock (coordinator#889; the fix that works is #906).
- coordinator#880's slow sync convergence explained by measurement, packet by packet, on its own
  flight, and fixed on the leader (#907, #912).
- A wind-response notebook along the control chain (coordinator#895).
- The lane's docs brought up to the tree (coordinator#813-#819), the ansible comments to what
  each role does (#819), and `bootstrap`/`no-scheduled-maintenance` retired into the image
  (#822, dotfiles-symm#122).
