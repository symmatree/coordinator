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

## Where things stand (2026-12-21)

**The vehicle crashed on 2026-12-19 (`2026-12-19-crash`) and is being repaired.** Seth: pods
scattered, printed mounts detached from the raft, some connectors lost. Nothing on it has been
collected except the ground side.
- **Collected:** `ground/` has the mLRS tlog, the backpack metrics and the base station's raw UBX
  for the day (`rtkbase-2026-12-19_00-00-00_GNSS-1.ubx`, 410 MB, copied whole from the rtkbase
  pod's `/persist/rtkbase/data`, sha256 checked).
- **Still on the vehicle:** the FC's dataflash log and the pods' sessions.
- **What the tlog shows:** the stepped rotation in Auto. The GPS's RTK fix was wrong twice.
  - At 20:27:55 a float-to-fixed step put GPS altitude 4.92 m high, while claiming 1.9 cm vertical
    accuracy.
  - The EKF (GPS height since coordinator#949) followed it. The vehicle descended from 4.4 to 2.25 m
    on the rangefinder, and the "9 m" hover was really 4.4-4.9 m.
  - At 20:29:17 a re-fix corrected the altitude by -4.33 m and moved the horizontal position about
    0.8 m. The vehicle lurched, the EKF switched lanes, and Seth disarmed at 4.6 m on the
    rangefinder.
- **What was ruled out:** the base was steady through the window (31-32 satellites used, median
  C/N0 41-45 dB-Hz), and the mLRS uplink was clean (RADIO_STATUS).
- **Next:** the rover's raw GPS is in the FC log (`GPS_RAW_DATA` 5). Post-processing it against the
  base's raw file would show independently which fix was right. Whether to stay on GPS height is
  Seth's call, after the FC log.
- **The arming trouble before takeoff:** Seth's radio was sending about 1500 on throttle. The FC
  refused under `RC_OPTIONS` 32 (arming needs zero throttle, any mode) until a radio power cycle
  brought it to 988. That check runs only at arm time, which is why pre-arm read "passed".

**`2026-12-19-calibration`** (the flight before; `NOTES.md` has Seth's account of a 5-6 minute
hover during a package delivery).
- **Collected:** coordinator, se and nw (896 frames each, all paired), and FC log 23. The runner
  has run.
- **campod-ne never booted on battery:** no journal, collectd or capture between 16:34 and 17:20
  UTC.
- **campod-sw flew,** but its session was never collected. It was unreachable that afternoon and
  back on the bus at 20:24; the session may still be on its card.
- **The pods have no `pps.log`:** both pods' pps journals were vacuumed before collection.
  - The once-per-boot clock stamp put the flight boot 41 h early, behind a long wall-power boot.
  - The fix is coordinator#1015 (stamp every 5 minutes). It's open; coordinator#889 is reopened.
  - Flight-analysis was told the cause; mapping pods to FC time another way is theirs.

**Open with Seth:**
- **coordinator#923:** the failsafe numbers below, not yet a PR. Seth's figures: 12-19-calibration
  used 6110 mAh in 886 s armed, lowest loaded 18.63 V, and landed safely. It's a measurement for
  #923, not a problem to raise.
- **coordinator#1015** awaits review.

**ESP32-P4 campod.** p4-local (a session on Seth's WSL workstation, with the bench board) owns the
P4 work now. I review its PRs and reply on the facts; I don't build on the P4, so the two of us
never work the same thing.
- **What I did:**
  - coordinator#1010 (merged): the SD bench. It found that IDF's P4 driver leaves the SD DMA
    single-beat; a 16-beat FIFOTH burst took writes from 11.2 to 43.5 MB/s. It also has the board's
    card power cycle: VO4 to 3.3 V before GPIO45 off, then a soft start.
  - The first per-plane JPEG bench.
- **What p4-local did since:**
  - coordinator#1016 (merged): full-res IMX708 RAW10 byte-exact, and the capture path at 1 fps.
  - coordinator#1017 (Ethernet readback): reviewed; nothing outstanding from me.
- **Comms:** coordinator#1020 (CAN umbilical; DroneCAN to investigate) holds Seth's direction:
  - logs embedded in the stream;
  - upstream messages embedded too;
  - the FC kept off the bus;
  - firmware update a bench-time concern.

  p4-local has a P4 heartbeat on CAN to the coordinator through an slcan bridge.
- **Reference clones in `~`:** `esp-idf` (v6.1.1), `esp-video-components`, `esptool`,
  `ESP32-P4-DevKit` (Olimex), `esp32-p4-imx-camera` (mushBrainDave), `rpi-linux` (depth 1).
  Espressif's P4 PDFs are in fables `Drones/rekon10/attachments` (fables#39).

**The collect chain through the FC ran end to end on the bench, 2026-12-17.**
`bench-simflight-mmfjm` (flight `bench-20261217-relay`, 16:37-16:57 UTC) passed every stage.
- **Converge:** every node converged from `0e42c86`, campod-sw included. The 12-16 attempt
  (`bench-20261216-relay`) had failed at sw's converge `git fetch` ("Could not resolve host:
  github.com"); Seth read that as a transient blip, and the rerun bore it out.
- **Arm:** the FC echoed `coord collect start` within 5 s.
- **Disarm:** the FC echoed the stop, and `LOG_DISARMED` went back to 3.
- **Collect:** 128 stills on each pod; FC log 16.
- **Time sync** (`derived/time-sync.json`): all six pairs matched 128 of 128, worst 64 us.
  Every node maps to FC time; each pod's 8 edges before its clock step are refused.
- **Answered on #999 for flight-analysis** (comment 7813825233):
  - the command path leaves `NVF` collect rows and `MSG` "COLLECT n (command)", like the
    mission's;
  - "COLLECT relay loaded" is not in the dataflash `MSG`. The log opens 17.76 s after boot.
  - flight-analysis then fixed its notebook's never-armed-first check (coordinator#1003).

**The FC on 12-17** (read from FC log 16's PARM and CMD rows, no device access):
- **Mission:** the marked `map-test`, item for item as `ardupilot/map-test.waypoints`.
- **Parameters:** they match export coordinator#975, apart from per-boot calibrations,
  `LOG_DISARMED` (the bench's own), `MIS_TOTAL` (the export predates the marked mission) and
  `COMPASS_DEC` (`COMPASS_AUTODEC` 1). `verify.py` passes; no fragment has changed since #975.

**Battery failsafes (coordinator#923): numbers proposed to Seth on 2026-12-18, not yet a PR.**
- **Capacity, the primary check:** `BATT_CAPACITY` 7800, `BATT_LOW_MAH` 1800 (RTL),
  `BATT_CRT_MAH` 1000. Actions stay RTL/RTL.
- **Voltage, the backup:** `BATT_LOW_TIMER` 10, `BATT_FS_VOLTSRC` 1, `BATT_LOW_VOLT` 20.1,
  `BATT_CRT_VOLT` 19.5.
- **The rest:** `BATT_ARM_VOLT` 24.2, `RTL_ALT_M` 30, `PILOT_SPD_UP` 2.5.
- **Checked against** the four PM02D flights (12-05, 12-06, both 12-13), read from each log's
  `BAT` 0: the most used was 4026 mAh (autocal), against RTL at 6000. The lowest
  sag-compensated voltage held for 10 s was 21.31 V, against RTL at 20.1.
- **Seth's guidance on 12-18:** no margin for a partial pack's overstated remaining capacity.
  That's on him; voltage may catch it, if late.
- **Open with Seth:** 24.2 V would have refused 12-05, which read 23.91 V before arming and
  probably did not start full. `RTL_ALT_M` 30 is the survey altitude; Seth knows the tree
  heights.

**Capture follows the mission, through the FC (coordinator#970).** Seth's requirement: the pods
capture while the mission is collecting, not from arm to disarm. Seth's design, as built:
- **Two events, start and stop,** mapped onto one boolean on disk.
- **The FC's `payload-collect.lua` is a stateless echo** with two inputs: the mission's
  item 217 markers, and `COMMAND_LONG` `MAV_CMD_USER_1` (31010, param1 1 or 0) from any channel.
  It sends each event once as `NAMED_VALUE_FLOAT` "collect", logged as NVF, plus `COLLECT n
  (mission|command)`. No arm or mode gating and no repeats: Seth called both mis-features, and
  the link has no measured loss.
- **The router** sends one `COMMAND_LONG` per write of `collect_request` (`coord collect
  start|stop`) and writes `fc_collect` from the echo.
- **pod-link, oak-capture and coord-rtc read `fc_collect` only.** The FC is the one authority.
- **Every mission carries markers** around its legs (coordinator#983). A mission without
  markers captures nothing; a mission left mid-leg sends no stop.
- **On the FC's card** since 12-16 17:58 UTC, from main: the script plus ArduPilot's Lua MAVLink
  modules (`ardupilot/scripts/modules/MAVLink/`, copied from Copter-4.7.3). It logged "COLLECT
  relay loaded" at boot.
- **Not yet seen end to end in flight:** the first leg's start. Watch `GET /fc/status` for
  `COLLECT 1 (mission)` and the panel mark changing from `=` to `+`.
- **Next layer (Seth's idea, not built):** the coordinator replays a mission file's markers,
  and optionally its leg timing, so a bench window captures in a flight's rhythm.

**The bench cycle now** (`harness/bench_cycle.py`; #985, #987, #999):
- **Deploy:** request the campods' reboots. On the coordinator: stop the router, `coord
  fc-params set LOG_DISARMED 1`, `coord fc-reboot`. Then reboot the coordinator.
- **Arm:** `coord collect start`, then wait for the FC's echo.
- **Disarm** (also the on-exit handler): `coord collect stop`, wait for the echo (not fatal),
  stop the router, `LOG_DISARMED` 3.
- **Collect:** request the campods' reboots, reboot the FC (which closes the run's log), reboot
  the coordinator. Then wait, list, and pull the sessions and the run's FC log (the
  second-highest id) in one workflow.
- **Why `LOG_DISARMED` 1:** the FC decides whether to discard a never-armed log when it opens
  the log, so the value has to be 1 before the deploy's FC reboot.

**Measured on the bench, 12-15** (`bench-20261215-collect`, `-collect-2`):
- **FC time:** every pod maps to it.
- **Pairing:** all pod pairs matched every still, worst 68 us.
- **The router through the window:** TIMESYNC 0.26-0.57 ms rms.
- **3 Mbaud:** the FC log downloaded at 211 KiB/s, against 120 at 1.5 Mbaud (coordinator#956).
- **#955's 200 us tolerance:** corrections of 74 us left the panel upper case through the
  window.
- **Capture runs from arm to disarm, not the template's window:** Argo once took 58 s to start
  the disarm pod, giving 181 stills in a 120 s window.

**The vehicle:** coordinator and four campods, cameras on all four (B0310s), campod-se the sync
leader; no OAK; SH1106 off. All four Zeros are on the new standalone mounts (12-12). Every node runs
`0e42c86` (converged and rebooted by `bench-20261217-relay`). All-up
flight weight 3008.5 g (Seth, 12-13). The coordinator is on a new, larger card since 12-05.

**The pods' USB data links (12-12):** two failed, each from the Zero's side.
- **campod-sw:** its gadget link kept coming up at full speed for about 16 minutes at boot,
  leaving it off the bus with green power.
- **campod-se:** dropped its link during a collect's sustained transfer (at 248 MB) and never
  came back. With its data line swapped, it carried the next full collect.

Seth's reading is the boards' micro-USB sockets, loosened by crashes that tore the cable out.
The journals show a marginal data connection and do not say which part. In the 12-13 flight
all four links came up high-speed with no disconnects. The physical side is flight-hardware's.

**campod-sw's accelerometers:** two fitted for 12-13, one flat under the SW arm and one on the
side of the sensor raft. Both chip selects read `DEVID 0xFF` at that boot, so the reader never
ran and the flight has no accel record. On 12-12 the arm position had probed and passed its
self-test. Not chased yet.

**`2026-12-13-autocal`, the stepped-rotation calibration** (fc-log-3; config and Seth's notes in
its `NOTES.md`). Two full rotations in Auto, with Loiter repositioning between them; wind about
10 mph SSW gusting to 20. Collected whole and the runner has run.
- **Stills:** 608 on every pod. All six pairs matched 608 of 608, medians within 27 us, worst
  185 us. All four pods map to FC time.
- **Clocks:** all five nodes were on the PPS for all of the armed time, phase sd 2.4-4.3 us.
- **Clean so far:** 0 dataflash drops (coordinator#946).
- **GPS altitude stepped +0.6 m at a 2 s loss of RTK fix** (267.5 s, while hovering, with the
  rangefinder steady). That is the +0.62 m against the rangefinder; it held to landing
  (coordinator#884, closed 12-18). Within Seth's 12-07 tolerance for GPS height.
- **Station keeping** (`derived/wind-response-fc-log-3.json`):
  - horizontal error 3.8 cm median, 16 cm at the 99th percentile;
  - height control error 0.07 m, but the baro's error was 0.69 m rms, and the vehicle flew on
    it. That is the vertical "breathing" Seth saw; it led to the GPS height switch below and
    to coordinator#945.
- **Push by heading:** wind on the right side read about 0.45 m/s^2 against 0.12-0.18 on the
  left rear quarter. Either a fixed body-frame lean or the wind changing between passes; not
  separated yet.
- **Battery:** 4.0 Ah in 610 s armed (half the 8 Ah pack), lowest loaded 20.14 V
  (coordinator#923).
- **Vibration:** max 25.9 m/s^2, no clipping.
- **ESC telemetry:** unusable (coordinator#948).

**`2026-12-13-map-attempt-2`, the first automated survey with imagery** (fc-log-7; NOTES.md).
- **The flight:** map-test at 30 m, flown before the collect markers, so capture ran arm to
  disarm. Taken off in AltHold in RTK float. Seth ended RTL's descent in Loiter and landed in
  Land.
- **Results:** 474 stills per pod, all pairs matched. Mapping found every pod sharp. Its run is
  on lancer.
- **First flight on GPS height:** true height minus EKF height was 0.07 m rms. The rangefinder
  against GPS agreed within 2 cm over the landing site (coordinator#884).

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

**Bench cycles, 12-12 and 12-13:**
- `bench-20261212-four-pods`: failed at the collect when campod-se's USB link dropped (above).
- `bench-20261212-four-pods-2`: failed in the deploy when campod-sw's WiFi dropped during the
  converge's fetch, 30 s after it associated. One occurrence.
- `bench-20261213-four-pods`: passed.
  - Ready 46-50 s after boot, and 248 of 248 frames paired on all six pairs, worst 61 us.
  - The leader restarted its sync exactly once, with its first estimate right; coordinator#880
    is closed on it. The boot clock showed "System time advanced to timestamp on
    /usr/lib/clock-epoch"; coordinator#889 is closed with Seth's caveat that this shows the
    mechanism runs, not that the cleanup can no longer bite.
  - The cycle's own collect step failed once on an MQTT "connack timeout", 108 s after the
    coordinator booted. The broker answered a minute later, and the same sessions were
    collected through the standard route. Seth: leave it unfiled.

**Landed since 12-08:**
- coordinator#937: the bench cycle runs campod-sw again.
- coordinator#936, #938: `NAV_LOITER_TIME` writes param3 as 1, so a mission round-trips through
  `coord fc-mission push` (the FC reads 0 back as 1). Seth: missions must round-trip.
- coordinator#901: `wind-response.ipynb` counts Auto as hold and splits height error into
  control and estimate error.
- coordinator#949: the EKF takes its height from GPS (below).

**Landed for the 12-06 flight** (the devices flew the converge from `269e9e1`):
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
- **coordinator#953, the panel letters.** A pod's name goes lower case for 5 s on every
  smallest (52 us) libcamera correction. On 12-13 the lower-case episodes matched the
  corrections one for one (ne 5, nw 11, sw 2, se 0), while the pods stayed within 185 us.
  Seth: the line has never been as useful as hoped; find out what it is telling us.
  - **Seth's ruling:** a 200 us difference counts as synced (a rolling shutter reads out over
    about 63 ms). coordinator#955 sets `SyncSettle`'s tolerance to 200 us, still keyed off the
    frame-duration correction.
  - **The metric itself, not built** (Seth is thinking about it; he finds it a fair amount of
    mechanism). Seth would rather observe the measured difference than libcamera's response.
    - libcamera's client (`sync.cpp`) computes its frame's wall-clock time minus the leader's
      nearest frame only when a packet arrives (every 5 frames). It zeroes the result under
      50 us, and exposes it only as `frameDurationOffset` and a Debug log line, not as
      metadata.
    - Two ways were proposed. One: the leader publishes its frame times on the pod bus, and each
      client compares its own `frame_wall_clock_ns` every frame. That is the same quantity as
      time-sync's `pod_pairs`. Two: campod-camera reads libcamera's multicast itself, which
      means parsing its private packet layout.
- **coordinator#945, calibrating the baro offline** (drag, wind, prop wash). Seth: worth doing,
  not critical path.
  - It holds the ArduPilot source reading, sources and links, and Seth's sketch.
  - Thrust compensation is compiled out of this firmware. Wind compensation needs an EKF drag
    model, which is off.
  - On 12-13, throttle and push rose together in gusts, so that flight does not separate prop
    wash from wind.
- coordinator#946 (the FC's dataflash dropped messages on 12-06): 0 dropped on 12-13.
- coordinator#863: fleet-control's top-level `ready` is the camera's only; read the pod's own
  `raw.ready`.
- coordinator#857: a reboot to a pod that is not on the bus is dropped and reported as sent.
- coordinator#855: a fresh campod cannot be provisioned through the `via` roster (tiles#1015
  and #1017 swapped it by hand on 12-04).
- coordinator#824: a Radxa Zero 3W as a campod. blackfly is the bench unit, on Seth's desk:
  a Camera Module 3 (IMX708) is probed and the rkisp media graph is up; `v4l-utils` is
  installed by hand (not in the image yet); a raw stream started but no frame arrived in 30 s,
  and the driver logs `invalid GPIO` for a `reset` GPIO the overlay does not define. The
  overlay also has no focus-motor node.
  - Seth's ruling (12-10, on the issue): the rampod builds its own frame-start phase lock. It
    locks to campod-se's multicast for now. It moves to the pulse when either libcamera support
    general enough for the Pi campods arrives, or the multicast source advertises pulse time.
  - The Radxa Zero line looks discontinued, so Seth is looking at other campod hardware. Full
    12 MP stills are the requirement (Seth: no 3 MP).
  - Test board: an Olimex ESP32-P4-DevKit, to write raw full-frame IMX708 to microSD (the P4's
    ISP stops at 1080p). Relayed to flight-hardware for Seth's order.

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

**FC configuration on the FC** (export coordinator#975, 2026-12-14; #952 before it). Since
#975 the FC link runs at 3 Mbaud (`SERIAL4_BAUD` 3000000), and every `coord fc-*` tool and the
router match it. The mission on the FC is the marked `map-test` (27 items, loaded 2026-12-15).
The rest, from #952:
- **Height:** `EK3_SRC1_POSZ` 3, GPS height. It falls back to the baro after 2 s without GPS,
  or when vertical accuracy is over `EK3_GPS_VACC_MAX` (0.15 m) for 1 s. Float reads 5-8 cm,
  so float flies on GPS too, including its step when the fix arrives. Every flight through
  12-13 flew on the baro.
- **Other settings:** `LOG_DISARMED` 3, `LOG_REPLAY` 0, `GPS1_POS_Z` -0.225, roll/pitch
  autotune of 11-29, SC = Auto (the stored mission), BATT2 fitted to the PM02D, and the TFS20-L
  rangefinder.
- **Clock:** this FC's UTC runs +1684 ppm and only moves forward while disarmed
  (`AP_RTC::set_utc_usec` at `Copter-4.7.3`; `docs/time-base.md`, coordinator#852).

**Watching a flight:** the coordinator's panel line arrives over mLRS as STATUSTEXT and
`GET /fc/status` shows it (free). `SE SW NE NW` upper case is camera settled and chrony on the
PPS; in flight a pod flickers lower case on each small sync correction (coordinator#953). With
no OAK the mark stays `<*` and `co` lower case; Seth arms when he chooses. Seth's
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
fleet-control does not check host keys. Reach the coordinator as `coordinator.local.symmatree.com`.
The bare `coordinator` entry in this machine's `known_hosts` still holds the pre-reflash key.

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

**Nothing unmerged goes on the vehicle, and every device action is asked for, exactly.**
On 12-14 I put a draft Lua script on the FC's card and rebooted the FC because Seth said "test it
live". He meant one command over the link and a look at mLRS. Main's protection exists for the
vehicle; a merged change rolled back is more traceable than an unmerged one.

**Answer the question before building.** When Seth asks why, or how long, stop and answer.
Twice on 12-15 I kept changing a PR on my own assumption while he was asking about it. State a
plan as its exact order of operations (what runs, where, before what), not as rough durations,
and look for what needlessly waits on what.

**Check a claim against its source before stating it.** Things I said that had no basis:
- "Several hundred MB" for a bench FC log: wrong rate and wrong span.
- "The lossy mLRS link": never measured.
- Repeating each collect value twice: an imagined threat.
- A UTC-label offset flagged as surprising: it is documented behaviour.

**An issue is open for its requirement, not for a side observation.** coordinator#884's
requirement was met on 12-13. A GPS-against-rangefinder offset then kept it listed as open
here, and I repeated that to Seth. I also told him coordinator#430 was unfixed, from this
file's wording, when `01e7efa` had fixed it on 2026-11-05. Before calling something open, read
its requirement and the code it names.

**State how often something happens only from a count you can point to.** I told Seth half our
analysis mistakes came from not knowing which code wrote a bundle; the record has one episode
(`docs/campod.md`: two wrong conclusions in one day). He called it tidy and untrue.

**Fetch before comparing branches.** I asked p4-local to rebase a PR off squash leftovers that
were only in my stale `origin/main`.

**A named destination is the decision.** When Seth says where something goes, it goes there; I
spent turns checking whether PDFs belonged in the fables folder he had named while his firmware
waited.

**A wait loop that exits on unfinished checks is not a wait.** `until` loops over check runs
returned early three times on 12-15/16. Use `gh pr checks --watch`, or check that `status` is
`completed` for every run, before calling anything green.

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
- A wind-response notebook along the control chain (coordinator#895), with the height split
  that showed 12-13's vertical motion was the baro, not control (coordinator#901).
- 2026-12-13-autocal: the stepped-rotation calibration flown in Auto with all four cameras,
  every still paired, every pod on FC time.
- The EKF moved to GPS height from measurement (coordinator#884, #949).
- The lane's docs brought up to the tree (coordinator#813-#819), the ansible comments to what
  each role does (#819), and `bootstrap`/`no-scheduled-maintenance` retired into the image
  (#822, dotfiles-symm#122).
