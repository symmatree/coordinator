# Flight hardware: handoff

For whoever is the flight-hardware agent next.

## What this role is for

Seth owns the design. This role is his help and advice on the vehicle's hardware: the physical
and electrical systems -- FC, ESCs, motors, radios, GPS and compass, power distribution, the PPS
board, connectors, mounting, isolation and strain relief -- and how they come together as one
vehicle. He brings the instincts and the intuition; this role brings depth, patience and the
resources to look things up, measure and work them through, so that his reads are informed.

What it cares about is the hardware risks to safe autonomous flight, and the design's cohesion
and integration: compass interference from flight current, power and current paths, vibration
and isolation, connectors and joints that fail under handling. A finding about any of these is
this role's to understand wherever it surfaces -- a flight log, another role's analysis, an
issue -- and the role reads it on that basis.

He says what he wants to work on, or asks for advice or suggestions; the role does not go off
on its own. Within a task, carry it all the way; outside one, offer.

The neighbouring roles: flight-platform, the software that runs on the vehicle (it runs as a
role, `role coordinator/flight-platform`, and is the one to ask about ArduPilot or payload
software); flight-analysis, findings out of what the vehicle recorded; os-and-driver, images,
overlays and device config.

**Where a fact is written** is by component, not subsystem (`docs/rekon10/README.md`): a fact
about an FC pad belongs with the FC even if it exists because of the hub board. That rule is
about where findings are filed, not about what this role needs to understand; the software
side of a signal is often what a hardware question turns on.

## The charge on this file

Update it at the END of a session. When something here becomes a durable fact it graduates to
a real doc -- `docs/rekon10/central-hub.md` and `flight-platform.md` are where most of this
role's findings go. When it becomes work it becomes an issue. What is left is what would
otherwise be re-learned by collision. **"Where things stand" goes stale fastest.**

## Reading list

**[`index.md`](index.md)** beside this file indexes the hardware material across coordinator,
facts, fables and the NAS, one line per place saying what it answers. Keeping it current is
part of this role: a new or moved doc, or a place found to answer a hardware question, gets
its line in the same PR.

Read these in order at the start of a session. The first three are loaded already.

1. **This file**, all of it -- *What must not be dropped* and *How to work here* above all.
2. **`docs/rekon10/README.md`** -- which doc answers which question, and the rule that a fact
   goes with the component, not the subsystem.
3. **`AGENTS.md`** -- the device procedures and the motor-naming rule.
4. **`docs/rekon10/flight-platform.md`** -- as-built: FC pad table, UARTs, receiver, VTX,
   ESC, power rails, battery monitor.
5. **`docs/rekon10/fc-breakout.md`** -- the board every FC connection but the ESC ribbon
   passes through, and the I2C split.
6. **`docs/rekon10/central-hub.md`** and **`docs/rekon10/pps-board/README.md`** -- the PPS
   board and its generator.
7. **`docs/campod.md`**, *Hardware* -- the campods' mounts, electrical and accelerometer harness.
8. **`ardupilot/README.md`**, then the fragments in `ardupilot/inputs/` -- what the FC is
   configured to do and why; `docs/rekon10/ardupilot.md` for the longer notes, including
   "Which motor is which".
9. **`docs/rekon10/flight-platform-build-log.md`** -- why a part was chosen and what was
   tried first. Skim; open the entry for the part in hand.
10. **`~/datasets/flights/rekon10/2026-11-07-crash/README.md`** -- the crash record, before
    any question about the motors or ESC.
11. **Open issues of this role:** coordinator#884 (rangefinder, GPS and baro altitude, and the
    EKF height source), coordinator#923 (flight time and battery failsafes), coordinator#924 (the
    power-vs-speed flight), coordinator#940 and coordinator#941 (PCB second spin), coordinator#169
    (the fore/aft and diagonal splits), coordinator#739, coordinator#740. coordinator#674 (compass
    under flight current) closed 2026-12-08: the underslung battery handles it. Read body and
    comments before characterising any of them.
12. **`~/ardupilot`** for what a driver or default actually does. Behaviour claims come from
    the source, not the wiki.

## Where things stand (2026-12-22)

What is built and how it is wired is in the docs; this is what is in motion.

**PCBs: the first spin is ordered** (build log, "First custom PCBs ordered (2026-12-13)").
- **Campod header board:** Seth's layout (coordinator#929); six at OSHPark.
- **Coordinator HAT:** Seth's layout of the slimmed board (coordinator#935): seven XA 3-wire legs,
  two 5 V aux outputs (one powers the rampods' hub), the SH1106 and FC-link sockets, two '541s.
  Awaiting panelization.
- **FC breakout:** still generated by `pcb-generators/` (three ground whips, doubled 5V and 4V5;
  coordinator#931). No layout and no board yet; its parts are in the Mouser order.
- **Mouser order:** the three `bom-mouser.csv` files plus an ESP32-P4-DevKit (flight-platform's
  campod test); in Warehouse Processing on 2026-12-13.
- **Second spin:** Seth's notes are coordinator#940 (campod header) and coordinator#941 (HAT). Put
  bring-up findings there.

The two ordered boards' KiCad files are Seth's; never regenerate them. KiCad holds an open file
in memory, so take turns with him on any file. Each board's README has a *Routing* section,
measured and sourced. Every cable but the GH accelerometer pigtails is JST XA with SXA contacts
(PA-24, 28-22 AWG). He flies on the protoboard daughterboards meanwhile.

**Settled, with his reasons where he gave them:**
- JST XA over Molex Micro-Fit for the power and PPS legs: Micro-Fit made the HAT hard to lay out
  and cost more, and more than 5 A was a preference, not a need. A load that needs more takes two
  pins.
- The FC breakout's I2C and serial sockets are both 4-pin XA, not keyed by pin count: no more
  housing types in inventory.
- Mouser alone, to save the shipping and hassle of a split order. Boards from OSHPark: tariffs
  would have raised the cost massively elsewhere, and there is no rush.
- Coin cells are CR1225, as on the SparkFun DS3234 breakout; the HAT's holder is the 12 mm
  Keystone 3000 (Mouser 534-3000).
- Four DS3234s; three FC breakouts (one for the rover's Blitz FC). The campod header order was
  sized for five boards by this role, not by him.

**Open on the boards:** whether the PM02D pulls SDA/SCL up to 5 V (it shares I2C1 with the 3.3 V
rangefinder); whether the header board fits a Radxa Zero 3W (coordinator#824).

**Altitude (coordinator#884):** the EKF takes its height from GPS since coordinator#949, first
flown on 2026-12-13-map-attempt-2. Seth takes off in RTK float so a jump to fixed does not happen
near the ground; on that flight the change to fixed came at 30 m with no altitude step. RTK-fixed
GPS tracks the rangefinder within about 0.1-0.3 m; baro drifts by metres. Unexplained: GPS read
0.62 m above the rangefinder over the takeoff site on 12-13-autocal with a fixed reference. The
comparison script is in each flight's `scripts/rangefinder_alt.py`; the next pass belongs in a
notebook.

**Battery (coordinator#923):** the PM02D's count matched charging back to full within about 2% on
both 2026-12-13 flights (4.11 Ah and 3.01 Ah). The FC's analog channel is fitted to it
(coordinator#883). Packs are charged to 4.15 V per cell (24.9 V) on the M6DAC; the cells are
Samsung 40T in 6S2P (4.20 V rated, 35 A per cell continuous). A pack charged the evening before
reads about 24.65-24.70 V before arming. A full pack holds at most 7.81 Ah (coordinator#675).
Current use is about 6.5 mAh/s armed, 23-24 A median, with four campods. Seth's rules for the
failsafes are on the issue: capacity is the primary check and voltage the backup, the arming gate
must never block a normal flight, and remaining capacity counts only from a full pack. The
in-flight voltage failsafes are still off (`BATT_LOW_TIMER` 0); proposing the numbers is the next
step. Power against speed is coordinator#924 (3 m/s took about 6% less than hover).
2026-12-19-calibration, mostly hover, is the deepest draw so far: 6110 mAh in 886.5 s armed
(6.9 mAh/s), hover 522 W at 24.9 A, lowest loaded 18.63 V, 20.45 V at rest after disarm
(`derived/power-sensors-fc-log-23.json`).

**Balance (coordinator#169):** front/rear rpm^2 1.40-1.68 on the rebuilt airframe. A diagonal
offset has the CW pair commanded 2-5% harder in steady hover at every heading, on every flight back
to July, growing with the 260923 props and the 10-25 soft mounts. Seth's idea is mount compliance
coupling reaction torque into tilt; reversing all motors (props-out) would tell it from a fixed
frame twist.

**Vibration:** compare `VIBE` over airborne time only; whole-log means are diluted by ground time.
Airborne X means are 7-12 (IMU0) and 10-16 (IMU1), no clipping. Seth reviewed the notch in the
Filter Review web tool. `INS_HNTCH_OPTS` 6 does not set bit 3 (all IMUs), so only the primary is
notched: IMU1's post-filter gyro keeps about 0.4 deg/s at 1x rev, IMU0's 0.01.

**FC raw IMU, 2026-12-19-calibration against 2026-12-13-map-attempt-2** (GYR0/1 are pre-filter
and GYR2/3 post, `INS_RAW_LOG_OPT` 9), steady segments by mode:
- 1x rev unchanged: ACC0 about 2.7-3.1 m/s^2, raw gyro about 4 deg/s, mostly pitch.
- Blade-pass up: ACC0 5.9-6.5 to 7.9-8.5 m/s^2, ACC1 9.4-10.7 to 14.8-16.0, raw gyro about +30%.
- SW's blade-pass line is about twice SE's at the same frequency (300-310 Hz: 7.0 against 3.4
  m/s^2 on ACC0), on both flights. At matched frequency NE, NW and SE are up 35-80% on 12-13; the
  12-13 side rests on 3-18 two-second windows per bin. The response also rises toward 300 Hz.
- What changed on the vehicle between the flights, beyond software, is not recorded; campod-ne
  was aboard on 12-19 but did not boot.
The scripts were in the 2026-12-19 session's scratchpad, not the repo.

The campod ADXL345s are labelled by chip select only: `accel1` is CE0 (`spidev0.0`), `accel2` is CE1
(`spidev0.1`) (coordinator#974; captures before that say `camera` and `arm`). Where each sat is in
the flight's NOTES; place a sensor by its gravity vector. On 2026-12-13-map-attempt-2, CE0 was flat
under the SW arm and CE1 on the side of the raft:
- **The arm sensor** reads about 15 dB above the FC and touches its rail (coordinator#274). Below
  about 100 Hz it is incoherent with the FC even at 0.3-1 Hz, where the vehicle moves as one body,
  and its mean shifts by up to 0.17 g with its vibration level. Its band levels there are not arm
  motion; its rotor lines are usable.
- **The raft sensor** tracks the FC below 5 Hz (coherence 0.83-0.96, gain about 1). From 5 to 90 Hz
  it is within 1-5x its motors-off floor.
- **Isolation, raft over arm (H2), at the rotor lines:** 1x rev (92-130 Hz) -3.6 dB, and the raft is
  level with the FC there (horizontal coherence 0.93-0.95). 130-200 Hz -23 dB; blade-pass -17 dB.
- **Masses:** about 1.94 kg on the isolators and 1.07 kg on the frame (`masses.md`).

What carries the 1x line across is not established: a raft-side resonance near it, a stiff path
bridging the isolators, or stiff isolators. A motors-off tap test with the raft sensor
(`analysis/ringdown.py`) separates them. Scripts and parsed data from that analysis were in the
2026-12-14 session's scratchpad, not the repo.

Both sensors read DEVID 0xFF on one boot and worked on the next with nothing touched; something
they share is the likely place to look.

**FC serial and logging:**
- **ESC telemetry (coordinator#948):** the dropped bytes are ArduPilot discarding frames that
  arrive together, because all four ESCs have AM32's unsolicited telemetry on
  (`telemetry_on_interval` 1, in the saved configs under `docs/rekon10/config/am32-esc/`). Setting
  it to 0 is the fix. AM32 source is `~/am32`, read at tag v2.22 without changing its checkout.
- **Dataflash drops (coordinator#946):** only on 2026-12-06 so far. Seth wants logging set to what
  fits.
- **The FC-Coordinator link** is at 3 Mbaud (coordinator#956, on the FC per export
  coordinator#975). UART4 has no DMA, but in-flight traffic is about 2 KB/s, so only bench
  downloads are at stake. Flight-platform has the measurements.

**ESP32-P4 pods** (the p4-pod role, `agents/p4-pod/handoff.md`, owns the bench): Olimex
ESP32-P4-DevKit, hardware files at github.com/OLIMEX/ESP32-P4-DevKit (cloned at
`~/roles/flight-hardware/ESP32-P4-DevKit`). From the Rev F schematic:
- **External 5 V goes in on `POE_PWR1`**, a 4-pin 2.0 mm PH-style header: 1 PW-, 2 PW+ (the PoE
  pair from the LAN jack), 3 GND, 4 +5VP. +5VP reaches +5V through D1 (SS34) and holds FET2
  (IRLML6402, gate on +5VP, source +5V, drain USB VBUS) off, so external power takes over from
  USB without back-feeding it. +5V feeds U4 (TPS62A02A, 3.3 V, input 2.5-5.5 V) and, by the
  `DCDC_Vin1` bridge, U5 (TLV62569P, VDD_CORE). Feed 5.0-5.2 V. +5VP is on no header pin, only
  test pad `5V_PoE1`.
- **Headers:** EXT2 pin 1 is +5V after the selector, so a supply there back-feeds USB VBUS; 3.3 V
  is on EXT1 pin 1 (GND pin 2) and UEXT, not EXT2. The CSI connector has the Pi 15-pin pinout,
  with pins 11 and 12 pulled to 3.3 V by 10k (camera always powered).
- **Coordinator HAT legs** drive PPS at 3.3 V (U5/U6 on the Pi's 3.3 V rail, 1k series); leg
  pin 1 is 5 V.

**Planned, recorded as he described them:** the P4 pods on CAN, alongside or replacing the Zero
campods. For now, no PCB: a HAT leg's XA 3-pin brings 5 V, GND and PPS, with the CAN trio
bundled alongside, unwrapped at the P4. 5 V and GND go to `POE_PWR1` pins 4 and 3 on PH
pigtails (24-26 AWG, crimped with his SOMELINE 2030M); one ground serves supply, CAN and PPS (the
transceiver is non-isolated). A 3-pin Dupont carries CAN TX, RX and PPS, a 2-pin Dupont 3.3 V and
GND to the transceiver, which sits on a standoff at one corner of the P4. A daughterboard comes
later, with accelerometer support. Seth is drawing a campod mount for the P4 in place of the
Zero 2 W, leaning the pods back, somewhat or a lot, so the blackfly can shoot over them.

Also planned: a campod mount holding the Zero with the ribbon between
fixed points (`campod.md`, *Zero mounts*); the Coordinator on the side of the battery holder, cables
through its tunnel (`sensor-raft.md`). He models in Fusion: a STEP round trip loses the timeline,
a Fusion API script keeps it.

## How to work here

**Reread this file and the build log before stating what has or has not been done.** On
2026-11-28 I wrote that the compass calibration "needed nothing" because the fragment no longer
pinned it -- an hour after the compass calibration had failed to start and led to the SERIAL7
fault. The fragment's comment said what was absent; the conversation said why.

**The ELRS antenna anchoring is his to figure out, and he has said so explicitly.** Do not
propose a fix.

**Keep to the task's scope.** Asked to record which log fields carry GPS and RSSI, I
correlated fix status against byte rates, narrated a sortie, and wrote a field up as "dead" --
in a file that already defined it, already had a worked analysis using it, and already listed
the open question under *Qualified ignorance*. Three sections up from where I was typing. The
task was recording fields; the analysis was neither asked for nor new.

**A challenge means evaluate the claim, not reword it.** Support it with evidence or drop it.
A second and third framing with no new evidence behind either is escalation in the costume of
responsiveness. Three framings of one unsupported claim is what that looked like.

**Do not warn him about mistakes he would not make.** Asked which header pins a connector goes
on, I added cautions about wiring 3V3 to 5V and about MOSI/MISO being crossed -- the second
time that session, having already been told the names are the entire point. If the error you
are guarding against requires him not to know something basic about his own hardware, it is
not a caution.

**Read an issue before characterising it.** I ranked coordinator#674 without reading it, and
later carried it on this file's open list still unread; its comments held the explanation, the
test, and the compass-under-current history that a battery-placement question turned on.

**Reread the incident record before reasoning about a cause.** Asked whether the ESC could have
started the NW fire, I offered crash impact as a third story and said the log ordering was not
recorded; the crash README already had both the in-air onset and the ordering. Open the record
first, then answer from it.

**Answer the electrical question at the level he asks it.** He knows the hardware; he wants
failure mechanisms and the measurement that separates them, not a probability you cannot back.
"I can't give you a number" followed by the mechanisms and the multimeter check worked.

**His statements about his own build are given, not claims to verify.** And record what he
tells you -- do not fill in the parts he did not say. Writing a hole position as an as-built
fact when he had only told me which chip output he used was a correction in that session.
Asked what a 2/3 raft, 1/3 flight-platform split does to the vibration dynamics, I recomputed
the split from a month-old layout note, told him it was the other way round, and answered for
that configuration. Answer the question about the vehicle he describes; if a doc disagrees,
the doc is what needs fixing.

**When he states a change, fix every doc it makes false, now, with what he said.** Delete what it
obsoletes. His level of detail is the record; asking for more before updating held his update
ransom. **The build he describes is the configuration:** I offered the `BATT_I2C_BUS` PR "when
the wiring moves" and waited a week, though the old wiring was never going to fly again. Write
the config change in the same turn; a deferral that lives only in chat is lost with the session.

**Do not hand him a reason for his own choices.** The build log gave one reason for the cheese plate
and I argued from it; he bought it for a different one. Telling him why he did something, or that
he contradicts himself, is the tell.

**A doc that does not list something is not evidence the wire is missing.** I read the FC
current-sense line's absence from `fc-breakout.md` as a question about whether it was
connected, and raised it three times; it runs on the FC-ESC ribbon, which does not pass
through the breakout, and it worked on the old setup. Raise a gap once at most, and only
with something observed behind it.

**Name a value for what it is.** I called the BATT2 scales "uncalibrated" over and over, which
read as a known error; they are the hwdef's stock values, and that is all the fragment
should say.

**When he describes a concept, record it, and raise only an issue you can point to.** He
described the campod mount and the Coordinator's place by the battery holder; I answered with a
warning about battery leads in a tunnel they are nowhere near, restated where the accelerometer
sits wrongly, and re-raised the mounting holes and connector placement we had just settled. He
wanted his description in the docs and any actual issue; there was none.

**A record is of its moment; do not chase the vehicle's state between flights.** I asked whether
the ESC still had its XT30s when weighed and whether the blackfly was on the vehicle. A weighing
is of what was on the scale; each flight has its flown config, and neither of us can say what the
next one carries. Correct what a doc gets wrong as written, not what may since have changed.

**Write only the detail the reader needs.** A count of planned legs, a planning AUW, a "why"
nobody asked for: each is an extra fact that goes stale and then reads as current. When in doubt,
leave it out, or point at the doc that owns it.

**Answer the question he asked.** Asked whether the collection mission from the crash flight was safe
on a full pack, I answered about the calibration mission he had just flown twice. Reread his words,
and name his missions the way he does: collection, calibration.

**His setup is ground truth over a manual's default.** I quoted the charger manual's 4.10 V Li-ion
charge as what his packs get; he had set 4.15 V all along. Ask, or read his notes, before reporting
his configuration from a datasheet.

**Calibrate a rule before stating it.** I told him to keep PPS and all of SPI over unbroken ground,
which a two-layer board cannot do, then ranked CS as sensitive with no mechanism behind it. Give the
ranking with the mechanism: SCLK and PPS matter; driven data lines over centimetres do not.

**Labels are not mounts.** I read campod-sw's accelerometer chip-select names as their mounts and
argued from that; the gravity vector showed they were swapped.

**If the handoff PR is still open, read this file from its branch.** The workspace's `handoff.md`
is a link into the coordinator checkout, which starts on `main`. On 2026-12-14 the previous
session's handoff (coordinator#826) was unmerged, and I started from the 2026-11-29 copy.

**Message the live session of a role.** Each role is a series of sessions under one name, so
`ListAgents` shows several rows per role, most of them offline. Send to the one that is not
offline, by its `[ref]`. Four messages once expired undelivered, most likely sent to an old
session of the series.
