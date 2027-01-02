# Experiments: the ESP32-P4 camera pod

*What we think is true of the pod, and the evidence for and against each. Form follows
[`mapping/house-model-experiments.md`](../../mapping/house-model-experiments.md).*

Evidence is cited by its run, a directory under `p4-bench/` on the NAS `datasets` share. What was running, on what board, with what
card, is in the run's `run.json`.

**Directional** marks a result from December's firmware, which was never reviewed or merged, on one board, one card (PNY Elite-X 64 GB) and
one camera. It says where to look. It is not confirmed until main's firmware reproduces it.

## 1. The card takes flight-size frames at one a second without losing any

*Directional. What we most need to be true.*

**For:**
- 2,400 frames of 5 MB, none lost, over four runs of three file switches each (`20261225-rollover-quiet-1` to `-3`, `20261225-can-rollover-1`).
- Flight stills from this camera come to about 4 MB split into planes at quality 90: medians 4.1 and 3.9 on two flights, 95th percentile 5.6
  and 4.7 (`20261225-planar-sizes`).

**Against:**
- The largest of those stills came to 6.6 MB. The card pauses for about 2.8 s at a time (claim 2), and the memory buffer covers that up to
  about 4.9 MB a frame, so a few large ones together would overflow it.
- At 7.6 MB a frame it does: 17 and 24 of 200 lost (`20261225-commits-overrun-1`, `20261225-can-overrun-1`). Every one was named in the
  recording, and no saved frame had another's label.
- The 5 MB frames were padding, all one size. The stills had already been processed, which takes out noise that makes a sensor's own frames
  bigger.

**If it fails,** lower JPEG quality is the remedy with numbers behind it: one still took 4.8 MB at quality 90, 3.9 at 85 and 2.9 at 75
([p4-jpeg-bench](../p4-jpeg-bench/README.md)). Storing differences between the colour planes is not: 11 to 19% bigger or 7 to 9% smaller, depending on how
it is done (`20261225-planar-diff`).

**Would decide it:** recordings of a lit, detailed scene on main's firmware, on each model of card we fly.

## 2. The card pauses by how much has been written, not by time

*Directional.*

**For:**
- 84 to 93 MB between pauses, at 5 and at 7.6 MB/s, in nine runs (the `rollover`, `can-rollover` and `overrun` runs).
- Resting does not put it off: with 30 s of almost nothing after every 60 MB, nine pauses came on the same schedule (`20261226-stall-rest`).
- At 0.25 MB/s the same 2.8 s of work is there, spread over about 17 small writes (`20261225-led-sweep-1`).

**Against:** one pause in `20261226-stall-rest`, at 674 MB, was off the schedule.

**Why it would:** a small fast buffer in front of slower flash, emptied when it is full (Seth). That it also drains while idle is what
`20261226-stall-rest` rules out for this card. What the card is doing inside is not known.

**On main's firmware** (`20270102-mainline-four-pods`, 126 to 166 MB a pod): the same card paused for 2.9 s at 4 and at 141 MB, and for 0.6 s at 54. The three pods with another
model of card did not pause at all, where this one would have at least once. So it may be this card and not cards.

**Would decide it:** a longer recording on the other model, past several times 90 MB.

## 3. Reserving a file during a recording brings on an extra pause

*Directional.*

**For:** of twelve files reserved at a quiet moment, five met a pause within a few frames (`20261225-rollover-quiet-1` to `-3`,
`20261225-can-rollover-1`).

**Against:** a pause also came early once with nothing being reserved (`20261225-rollover-3`).

**What it costs:** nothing seen, when the file is reserved just after a pause. Reserved as soon as the last file was started, one frame was lost
in three runs, where a reservation and a pause fell together (`20261225-rollover-2`). Three runs each way do not show that one is better.

**What the firmware does about it** is in [its README](../p4-campod-bench/README.md), "Reserving the files".

## 4. Each capture's middle stays within 200 us of the pulse

*Shown on main's firmware by four pods at once, indoors.*

**For:**
- Four pods recording together for ten minutes, 600 frames each: the same 600 seconds from all four, the worst frame 35 us from its pulse, and
  no two pods more than 34 us apart in any second (`20270102-mainline-four-pods`).
- December's, directional: 225 frames, worst 36.5 us (`20261225-pps-lock-dark`), and 585 in each of three runs with the card busy, worst 36
  (`20261225-rollover-1` to `-3`). The camera's own clock drifts 5.4 to 6.6 us a frame, and a frame's end scatters by under 0.5 us
  (`20261225-pps-free-run`).

**Not covered:** any temperature but a room's, vibration, or a lost pulse in flight. All of it is by the pod's own stamps, which is claim 5.

**Would take it further:** a recording in flight.

## 5. The stamps say when the light was collected

*Directional.*

**For:** the coordinator's PPS light goes out at the pulse, and where it goes out in the picture puts the middle row 0.05 ms from where the stamps
do (`20261225-led-sweep-2`).

**Against:**
- The same test at a shorter exposure was 0.34 ms out (`20261225-led-sweep-1`).
- Both make a row take about 25.2 us, where the sensor's clock says 26.29. Mains flicker in three frames of `20261225-pps-lock-cold-start` agrees
  with the sensor, at 26.33, so the fault is thought to be in the test. It has not been found.

**Would decide it:** the light filling more of the frame's height, and its going out at the pulse checked with a scope.

## 6. The brownout came from the card's switch being held on too long at a time

*Directional. Fixed, and the cause is a theory.*

**For:**
- Switching the card on connects an empty 47 uF to the rail the P4 runs from. The pulses that did it were as long as the code took to
  run.
- One build browned out on 15 of 15 resets, and another, before and after it on the same bench, on 0 of 15 both times (`20261225-brownout-ab`). The two had the same
  switch-on code.
- With the pulses timed in hardware, 0 of 45.

**Against:** neither a pulse nor the rail has been measured.

**Would decide it:** one pulse made long on purpose, or a scope on the rail.

## 7. Being on the CAN bus costs a recording nothing

*Directional, one run of each.*

**For:** 600 frames of 5 MB, none lost, and the lock within 22 us (`20261225-can-rollover-1`), as without the bus.

**Against:** with frames too big for the card, 24 of 200 were lost (`20261225-can-overrun-1`) against 17 without it (`20261225-commits-overrun-1`).

On main's firmware every recording is on the bus. Four of 600 small frames lost none (`20270102-mainline-four-pods`), which asks little of the card.

**Would decide it:** claim 1, on main's firmware.
