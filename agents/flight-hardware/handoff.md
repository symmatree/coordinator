# Flight hardware: handoff

For whoever is the flight-hardware agent next. This role owns the **physical and electrical
systems of the flight vehicle**: FC, ESCs, radio, GPS, power distribution, the PPS
distribution board, connectors, physical mounting and strain relief. Distinct from
flight-platform (software that runs on the vehicle), flight-analysis (findings out of what
the vehicle recorded), and os-and-driver (images, overlays, device config) -- each of which
has its own handoff. flight-platform runs as a role (`role coordinator/flight-platform`,
package `agents/flight-platform/`) and is the one to ask about ArduPilot or payload software.

The boundary that actually matters is not the subsystem, it is **who the fact belongs to**.
`docs/rekon10/README.md` has the rule: by component, not by subsystem. A fact about an FC pad
belongs with the FC even if it exists because of the hub board. When you find yourself
explaining what software does with a signal, you have left.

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
7. **`docs/campod-electrical.md`** -- the campod accelerometer harness.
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

**SERIAL7's receive leg is open** (found 2026-11-28; build log, "SERIAL7 receive leg open on the
breakout"). Over mLRS, telemetry reaches the ground and nothing reaches the FC: no parameter
download, no calibration prompts, no corrections. Until it is repaired, nothing that needs the
ground-to-FC direction over mLRS works, corrections included (`docs/rtk-corrections-path.md` is
the path as confirmed 2026-11-03/04).

**Calibration on the spare FC:** the accel six-pose is done (2026-11-28, export #769; pinned by
coordinator#770). **The compass calibration has not been done.** Its old values came out of
`gps-compass.param` in coordinator#764 because they were going to be replaced; the new ones go
in from the export after it runs. It was tried over mLRS on 2026-11-28 and MP's compass page came
up empty because the parameter download never arrived, which is how the SERIAL7 fault was found.

**The rangefinder is tied under the right-front arm** (2026-11-29), after working on the bench
over UART. Its fragment is `ardupilot/inputs/rangefinder.param`; coordinator#779 sets its position
for this mount. Its first run on the vehicle, over I2C, is the check.

**Motor direction:** last report (2026-11-25) was that configurator positions 2 and 3 had been
reversed (SW, NW), so 2 needed undoing and 4 (SE) reversing. Whether that is done is not
recorded; NW and SE are the CW pair (`ardupilot.md`, "Which motor is which").

**Open PRs:** coordinator#771 (this file, and the facts it moved into docs), coordinator#779
(rangefinder position).

**Next, once SERIAL7 is repaired:** the compass calibration's export pins into
`gps-compass.param`; that fragment's header line saying the calibration "is pinned below" is
corrected in the same PR.

## How to work here

**Reread this file and the build log before stating what has or has not been done.** On
2026-11-28 I wrote that the compass calibration "needed nothing" because the fragment no longer
pinned it -- an hour after the compass calibration had failed to start and led to the SERIAL7
fault. The fragment's comment said what was absent; the conversation said why.

**The ELRS antenna anchoring is his to figure out, and he has said so explicitly.** Do not
propose a fix.

**Stay in the lane.** The worst failures in the session that produced this file were drifting
out of it: asked to record which log fields carry GPS and RSSI, I correlated fix status
against byte rates, narrated a sortie, and wrote a field up as "dead" -- in a file that
already defined it, already had a worked analysis using it, and already listed the open
question under *Qualified ignorance*. Three sections up from where I was typing.

**A challenge means evaluate the claim, not reword it.** Support it with evidence or drop it.
A second and third framing with no new evidence behind either is escalation in the costume of
responsiveness. Three framings of one unsupported claim is what that looked like.

**Do not warn him about mistakes he would not make.** Asked which header pins a connector goes
on, I added cautions about wiring 3V3 to 5V and about MOSI/MISO being crossed -- the second
time that session, having already been told the names are the entire point. If the error you
are guarding against requires him not to know something basic about his own hardware, it is
not a caution.

**Read an issue before characterising it.** Calling coordinator#674 a top risk without reading it
put a made-up ranking in front of him; its comments already held the explanation and the test.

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
