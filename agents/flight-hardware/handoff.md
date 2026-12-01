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
11. **Open issues of this role:** coordinator#674, coordinator#739, coordinator#740, and
    coordinator#169 (the fore/aft split). Read body and comments before characterising any
    of them.
12. **`~/ardupilot`** for what a driver or default actually does. Behaviour claims come from
    the source, not the wiki.

## Where things stand (2026-11-29)

What is built and how it is wired is in the docs; this is what is in motion.

**Calibration:** the accel six-pose is done (2026-11-28, export #769; pinned by
coordinator#770); the compass calibration, from export coordinator#777, by coordinator#783.

**The rangefinder is tied under the right-front arm** (2026-11-29), after working on the bench
over UART. Its fragment is `ardupilot/inputs/rangefinder.param`; coordinator#779 sets its position
for this mount (merged). Its first run on the vehicle, over I2C, is the check.

**Motor direction:** last report (2026-11-25) was that configurator positions 2 and 3 had been
reversed (SW, NW), so 2 needed undoing and 4 (SE) reversing. Whether that is done is not
recorded; NW and SE are the CW pair (`ardupilot.md`, "Which motor is which").

**Open PRs:** coordinator#771 (this file, and the facts it moved into docs), held open and
updated as the session goes.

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

**Write what he asked to have written; disagree with him in the conversation, never in the doc.**
Asked to note that a source names Molex 54548-2271 as the Zero's camera connector, I wrote a
section that led with a weaker Raspberry Pi "compatible with" note and labelled only his part
"unverified" -- a doc that said he was probably wrong, which I would then have cited back to
him. If a claim looks doubtful, say so to him and let him decide what the doc says.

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

**Cross-session messages are unreliable.** Four messages to another session's socket expired
undelivered with no prompt shown to him, and he was attached at the time. A finding that needs
to survive belongs in the repo, not in a message.
