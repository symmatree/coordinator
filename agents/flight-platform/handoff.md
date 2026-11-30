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

## Where things stand (2026-11-30)

**The vehicle is rebuilt after the 2026-11-07 crash.** New motors, slightly soft mounted; a
replacement ESC on stock AM32 v2.22; the flight FC is the former backup, on Copter 4.7.3.
IMU and compass recalibrated and roll and pitch autotuned on 2026-11-29 (coordinator#782,
flight `2026-11-29-autotune`). Seth plans a flight on 2026-11-30.

**FC configuration in flight since then:**
- The TFS20-L rangefinder (`rangefinder.param`) is applied (#776). With `RNGFND1_TYPE` set,
  arming fails "Rangefinder 1: Not Detected" whenever the sensor is not on the bus. The EKF
  uses it as its height source near the ground (`EK3_RNG_USE_HGT` 70), and terrain-frame
  waypoints follow it (`WP_RFND_USE` 1).
- SC engages AutoTune (`RC10_OPTION` 17, #780); Auto has no switch while that holds.
- coordinator#785 (logging: `LOG_DISARMED` 3, `LOG_REPLAY` 0, so one log per flight) was
  open at the time of writing.
- The #782 export had `GPS1_POS_Z` -0.125 against the fragment's -0.225 (#778, the taller
  mast) and every `MAV3_*` stream rate at 4 against the fragment's 1/0: Mission Planner over
  ELRS sets and saves those, as `rc-modes.param` records. Seth said he would apply #778.

**The payload is reassembled (2026-11-29):** coordinator and all four campods; accelerometers
on campod-sw only; no OAK aboard; blackfly waits for a bigger cheese plate; the coordinator's
SH1106 left off (unresponsive after the crash).
- campod-nw and campod-sw report `libcamera reports NO cameras` -- ribbons to reseat, then a
  reboot to re-probe. campod-sw is the sync leader (`CAMPOD_SYNC_LEADER`), so ne and se have
  nothing to sync to until it has a camera, and `harness/bench_cycle.py` waits on all four
  campods' `ready`.
- The coordinator's DS3234 came up with OSF set and its time lost after a power-off, while
  the 1 Hz kept running; the FC's GPS time set it again through `coord-rtc-feed`. Whether
  the backup supply holds the chip is flight-hardware's question.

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
10 s raw counters, about 7 boots kept, written with nobody touching the device.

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
