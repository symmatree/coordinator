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
    EKF height source), coordinator#169 (the fore/aft split), coordinator#739, coordinator#740.
    coordinator#674 (compass under flight current) closed 2026-12-08: the underslung battery
    handles it. Read body and comments before characterising any of them.
12. **`~/ardupilot`** for what a driver or default actually does. Behaviour claims come from
    the source, not the wiki.

## Where things stand (2026-12-05)

What is built and how it is wired is in the docs; this is what is in motion.

**The three PCBs (2026-12-11):**
- **The campod header board** is laid out by Seth (coordinator#929) and ordered from OSHPark. Its
  KiCad files are his; do not regenerate it.
- **The HAT** was slimmed to the first board's needs (coordinator#933): seven XA 3-wire legs, two
  5 V aux outputs (one powers the rampods' hub), the SH1106 and FC-link sockets, two '541s. Seth is
  starting its layout, so treat its KiCad files as his from now on.
- **The FC breakout** is still generated. It has three ground whips and doubled 5V and 4V5
  (coordinator#931); it has no outline yet.

All power and PPS legs are JST XA (coordinator#927), so every cable but the GH accelerometer
pigtails crimps SXA contacts (PA-24; 28-22 AWG). Each board's README has a *Routing* section on
which lines are layout-sensitive. KiCad holds an open file in memory, so take turns on a file
with him. He does not plan to wait for the PCBs before flying.

**The Mouser order** is the three `bom-mouser.csv` files plus the ESP32-P4-DevKit for
flight-platform's campod test: 36 lines, about $288 on 2026-12-11. Whether it is placed is not
recorded. Pricing used the Mouser and Digi-Key APIs (keys in `~/.config/mouser/credentials` and
`~/.config/digikey/credentials`); the script was scratch.

**Settled in conversation, with his reasons where he gave them:**
- All three boards order from Mouser alone, to save the shipping and hassle of a split order.
- The FC breakout's I2C and serial sockets are both 4-pin XA, not keyed by pin count: he does not
  want more housing types in inventory.
- One terminal family per connector type (Micro-Fit 43030-0007, 20-24 AWG; he will use 22 AWG
  wire), so there are no near-identical terminals to confuse.
- Four DS3234s, and three FC breakout boards (one for the rover's Blitz FC). The campod header
  board's order is sized for five boards; that count was this role's, not his.
- The campod header board fits the vertical GH sockets; the side-entry footprints stay on the
  edge, unfitted, so a stack-of-Zeros layout stays possible.

**Open on the boards:**
- Whether the PM02D pulls SDA/SCL up to 5 V; it shares I2C1 with the 3.3 V rangefinder. A meter
  on its SDA with nothing else connected answers it.
- coordinator#824 plans Radxa Zero 3W campods. Whether the header board fits a Radxa (the parts
  around its mounting holes stopped the Zero mount; `campod.md`, *Zero mounts*) and how its 5 V
  header pins relate to its USB-C power are unchecked.

**Routing, as discussed (2026-12-05), for when he lays out:** two layers, bottom mostly a ground
pour, signals on top with short bottom-side crossings; keep crossings from slicing the pour under
the PPS legs and SPI. On the HAT, the 10 A path as top-side pours (or 2 oz copper) with several
vias per layer change, the power section grouped along one edge, the INA219 sense traces Kelvin-
connected at the shunt's own pads, wide thermal-relief spokes on the high-current through-hole
pads. Decoupling caps at the pins with their own via to ground. The Kelvin connection is a board
requirement and belongs in `coordinator-hat/README.md` *Before routing* once he starts routing.

**From the issue survey (2026-12-03), offered and not yet taken up:** coordinator#739 -- the
Lucid's top-side image in `~/ardupilot` (hwdef `TBS_LUCID_H7/Top.png`) labels pads AirS, Vbat2,
Cur2 and RSSI, the four ADC candidates the issue could not confirm; coordinator#239 -- its premise
predates the 2026-11-29 recalibration; coordinator#169 -- no data point yet from the rebuilt
airframe.

**Battery monitors (2026-12-06):** on 2026-12-05 the FC analog channel (`BAT` 1, the hwdef's
stock scale) counted 0.52x the PM02D while armed and read zero at ground-idle current; 11-29's
fit was 0.48. Recharging took 4.21 Ah, an upper bound on that flight's use; the figures are in
that flight's `NOTES.md` on the NAS. He suspects the PM02D is the correct one. In-flight current
cannot be clamp-measured, so the charger bound is the check. `power-sensors.ipynb` on log 37
has fitted it: coordinator#883 (merged 2026-12-07) sets `BATT2_*` to match, taking the PM02D
as the reference; it is on the FC once that fragment is applied and re-exported. Measuring the
shunts directly (four-wire, at a known bench current) is a later check.

**Vibration (2026-12-06):** he reviewed the harmonic notch himself in ArduPilot's Filter Review
web tool. The motor soft mounts are first recorded on 2026-10-25; the last flight before it with
an FC log is `archive/260923-new-props`. The motors themselves changed after the 2026-11-07
crash, so comparing 260923 with a recent flight changes both. A `vibration-spectrogram.ipynb`
comparison of the two was offered, not yet run.

**CAD:** he models in Fusion. A STEP round trip loses the timeline; a Fusion API script keeps
it, and OpenSCAD (as `oak-d-mount.scad`) suits parts this role would own end to end.

**Planned, recorded as he described them:** a campod mount holding the Zero with the camera
ribbon between fixed points on it (`campod.md`, *Zero mounts*), and the Coordinator on the side
of the battery holder with the cables through its tunnel (`sensor-raft.md`).

**Altitude (2026-12-07):** the rangefinder works (coordinator#884, first results there); RTK-fixed
GPS tracks it within about 0.3 m and baro drifts by metres. `docs/flight-data-interpretation.md`,
*Altitude*, holds the method and what to trust. The same issue carries moving the EKF's height
source from baro to GPS, with Seth's criteria in its comments: routinely getting and holding RTK fixed,
and/or relying on the rangefinder near the ground. The comparison script is in each flight's
`scripts/rangefinder_alt.py`; the next pass belongs in a notebook.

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

**Cross-session messages are unreliable.** Four messages to another session's socket expired
undelivered with no prompt shown to him, and he was attached at the time. A finding that needs
to survive belongs in the repo, not in a message.
