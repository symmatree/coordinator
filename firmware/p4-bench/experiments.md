# Experiments: the ESP32-P4 pod on the bench

*What has been tried on the P4 pod, what was observed, and what would decide the open questions. Form
follows [`mapping/sim/experiments.md`](../../mapping/sim/experiments.md).*

**Read all of this as directional at most.** It suggests what to look for and is not evidence about the firmware we have.

- **Nearly all of it ran on firmware that was never reviewed or merged:** images built from commits on coordinator#1039's
  branch, which is not going to main, changing from one run to the next. A few of those commits are on no branch any more. Of the runs
  below, only those on 74c5cfd and 27e8fbc were on commits that are on main.
- **None of it has been repeated** on main's firmware since it was split up (coordinator#1042).
- **One of everything:** one board, one card (PNY Elite-X 64 GB), one camera module, indoors, and often one run.

Each run keeps the image that ran. The scripts and steps named here are in `firmware/p4-bench` on branch `p4-card-stalls`, as they were
when the runs were made.

**The runs of topics 1 to 5 had no CAN in the firmware** (Seth, 2026-12-25). A pod handles the bus while it
captures, so what they say about timing, stalls and losses is to be seen again with it running: topic 6.

## Method

- **A run** is a directory under `p4-bench/` on the NAS `datasets` share, never edited: the raw
  console and stream logs, the image that ran, and `run.json` with its commit, CI build and hashes.
- **Running one:** `bench_run.py` takes an image from a CI build, flashes it, records
  from reset and writes the directory.
- **Results** come from a notebook or script here, run on that directory. The executed notebook goes
  beside the run.
- **A question is written down before its run,** with what would decide it.
- The runs marked * were assembled afterwards from a session's scratch files. What is missing from
  each is in its `run.json`.
- **The bench** a run was on is an entry in `boards.json` -- board, chip, card, camera
  module, supply, wiring -- copied into `run.json`. A part changed for one run is given with `--set`.

What each flash was for, and what a pod with no USB would need in its place, is in
[`flashes.md`](flashes.md).

## Doing it again

For another board or chip, or when something nobody was watching turns out to matter:

1. **Another board** gets its own entry in `boards.json`. The camera's register partition is flashed once per board
   ([p4-imx708-bench](../p4-imx708-bench/README.md)).
2. **The same source on another chip:** `gh workflow run build-firmware.yaml --ref <branch>` builds a
   branch's head. A run's `commit` is the source it was built from.
3. **The same image again:** `--from-run <run directory>`.
4. **Run each topic's steps** and compare with its *Observed*:

| topic | steps, for `bench_run.py <name> --steps` | result |
|---|---|---|
| 1, 3 | `rollover.json` | `stall_schedule.py`; the `lock` lines of the recording's log |
| 4 | `overrun.json` | `check_commits.py` |
| 5 | `led-sweep.json` | `split_stream.py`, then `led_sweep.py` with `--exposure-lines 760` and the recording's `--stem` |
| 7 | `update-*.json`, `held-back.json`, with `--put` and the test images kept in those runs | `bus.jsonl` |
| 8 | `stall-rest.json` | `stall_schedule.py` |

   Not steps, and needing an image of their own: topic 1's free-running camera ([`p4-pps-bench`](../p4-pps-bench/README.md)); topic
   2's brownout; topic 3's reserving at once, which only its runs' kept image does.

   **A run stands on its directory, not on a branch.** Each keeps its image. The commits named here from before 5947135 were tried on the way,
   and some are on no branch any more.

5. **A variable found late:** `run.json` and the console's first lines (reset reason, chip revision,
   card, register source, ELF hash) say what is known of each past run. Add it to `boards.json` from
   then on, and vary it alone against an earlier image.

## Runs

| run | firmware | what | topic |
|---|---|---|---|
| `20261225-pps-free-run`* | `p4-pps-bench` 74c5cfd | camera free-running at 1 s, 25 min, eight frame-length steps | 1 |
| `20261225-brownout-loop`* | `p4-campod-bench` f764dc9 | 330 s of resets at the card switch-on; the run never starts | 2 |
| `20261225-brownout-ab`* | 74c5cfd, f764dc9 | 15 resets of each build, A-B-A | 2 |
| `20261225-pps-lock-dark`* | f764dc9 + e00e0a9 | 15 resets, then 240 frames with the lock, 0.24 MB a frame | 1, 2 |
| `20261225-pps-lock-cold-start`* | the same | power removed and restored; 240 frames | 1, 2 |
| `20261225-stream-open-timing`* | 27e8fbc | three starts, the steps before the first frame timed | 3 |
| `20261225-rollover-1`, `-2`, `-3` | `p4-campod-bench` 3b67b61, rollover image | 600 frames of 5 MB, the next file reserved from the start of each | 1, 3 |
| `20261225-rollover-quiet-1`, `-2`, `-3` | d70087f, rollover image | the same, reserving only after a stall has passed | 3 |
| `20261225-commits-overrun-1` | 4ef8f15, overrun image | 200 marked frames of 7.6 MB | 4 |
| `20261225-commits-reset-1` | the same image | four starts, each reset about 45 s in | 4 |
| `20261225-led-sweep-1` | d658db1, ledsweep image | the lock point stepped +/-32 ms at 5 ms exposure, a dark room | 5 |
| `20261225-led-sweep-2` | 5824aad, ledsweep image | the same at 20 ms exposure | 5 |
| `20261225-can-1mbit-frames-lost` | c8bd6c1 | the first image on the bus, at 1 Mbit/s; it answers, and its messages arrive in part | 6 |
| `20261225-can-smoke` | 8c6ba13 | the same at 250 kbit/s: two starts under one name | 6 |
| `20261225-can-rollover-1` | 8c6ba13 | 600 frames of 5 MB with the bus running | 1, 3, 6 |
| `20261225-can-overrun-1` | the same | 200 marked frames of 7.6 MB with the bus running | 4, 6 |
| `20261226-can-slots` | 5947135 | two starts, reports in slots; the last flash over USB | 6 |
| `20261226-update-good`, `-crash`, `-mute`, `-cut` | from 5947135, to images of 61a3dd0 | updates over CAN | 7 |
| `20261226-three-restarts`, `-held-back` | from 5947135, to an image of 61a3dd0 | restarted quickly over the bus; then an update and a recording | 7 |
| `20261226-stall-rest` | 5947135 | bursts of 60 MB with 30 s of nearly nothing between | 8 |
| `20261225-planar-sizes` | `planar_sizes.py` | 180 stills of two flights as four planes | 3 |

## 1. Holding the capture on the PPS

**Observed.**
- Free-running: a frame-length write moved the third frame after it, on 8 of 8 steps. The camera
  drifted 5.4 us a frame at the start and 6.57 after 17 min; the frame-end stamp scattered by at
  most 0.44 us about a minute's straight line ([p4-pps-bench](../p4-pps-bench/README.md)).
- Locked, twice, 240 frames each: inside 200 us from the sixth frame. In `pps-lock-dark`, 225
  frames from ten later: none outside, worst 36.5 us.
- The PPS LED on the coordinator's board, in `pps-lock-cold-start`'s frames: lit in 7 of 7 locked
  frames, at rows read about 5 ms before the pulse by our stamps; off in one unlocked frame, read
  about 330 ms after one.

- Locked with 5 MB a frame going to the card (`rollover-1` to `-3`): 585 frames counted in each,
  none outside 200 us, worst 33.0, 35.8 and 33.9 us.

**Not established.**
- That the stamps say when the light was collected. The LED agrees with them only to within the
  5 ms. *Would decide it:* the lock point moved so the pulse falls on the LED's rows, and the
  row where it goes out compared with the row the stamps predict.
- More than one camera module, or any temperature but the room's.

## 2. The brownout at card switch-on

**Observed.**
- Same board, card, cable and supply, minutes apart: 0 of 15 resets browned out on 74c5cfd, 15 of
  15 on f764dc9, 0 of 15 on 74c5cfd again. The two have the same switch-on code.
- The reset comes 1.0 s after the firmware starts, when the switch-on pulses begin.
- With the pulses timed by the LEDC and spread over a second (coordinator#1037): 0 of 30 resets, and 0 of 15
  merged with f764dc9. The 30-reset console was not kept.
- One cold start, both supplies removed, the card left alone: it came up.

**Theory.** The old pulses were as long as the code took to run; a build that stretches one connects
the card's empty 47 uF to the 3.3 V rail for long enough to pull it under the detector's 2.6 V.
Neither a pulse nor the rail has been measured. *Would decide it:* the LEDC version with one pulse
made deliberately long, looking for the length at which the brownout comes back; or a scope on
EXT1 pin 1.

## 3. Recording past one file

The stream is written to files reserved whole beforehand, 1,006,632,960 bytes each. A flight needs
several.

**Observed.**
- Reserving one took 6.0, 3.0 and 2.9 s, and deleting the last run's 1.9 s (2 GB) and 1.0 s (1 GB)
  (`stream-open-timing`).
- 180 stills from the middle of two flights, as four planes at quality 90: median 4.1 and 3.9 MB a
  frame, 95th percentile 5.6 and 4.7, largest 6.6 (`planar-sizes`). Taken from finished JPEGs, so
  without sensor noise.
- The buffer is 14.9 MB. In the 2026-12-19 runs at 4.8 MB a frame, card stalls of up to 3.1 s took it to
  13.8 MB with nothing else on the card
  ([p4-jpeg-bench](../p4-jpeg-bench/README.md)).

**Question.** Can the next file be reserved while this one is being written, without losing frames?
(Seth: reserve the next as soon as this one is started.)

**The run,** written before it: `rollover`, 600 frames at 1 Hz, each padded to 5 MB, in files of
1,006,632,960 bytes: three rollovers. A task below the writer reserves the next file as soon as one is started, 16 MB
a step, because FatFs locks the card for the length of a call.

- **It works** if all 600 frames are written, none is dropped or overrun, the encoder never
  waits for the buffer, and each switch finds its next file ready.
- **It fails** if frames are lost, or the buffer fills, while a file is being reserved or switched.
- **It says nothing** if the losses come with no reservation running: that is this card's own stalls
  at 5 MB, and needs the same run without the reservation.
- **Expected,** from the 2026-12-19 runs: about 250 ms a frame, some over 1 s from card stalls. No
  expectation for the reservation's effect.
- **One run is one observation.** The stalls are irregular, so it is run three times.

**Observed, three runs.** By the terms above, runs 1 and 3 worked and run 2 failed.

| | run 1 | run 2 | run 3 |
|---|---|---|---|
| frames written, dropped | 600, 0 | 600, 0 | 600, 0 |
| frames overrun | 0 | **1** | 0 |
| encoder waited for the buffer | 0 | **1.0 s** | 0 |
| fullest buffer, of 14.9 MB | 13.7 | 13.7 | 13.7 |
| switches; longest | 3; 4.9 ms | 3; 4.7 ms | 3; 9.5 ms |
| reserving, s | 4.0-7.9 | 4.0-9.8 | 4.1-9.9 |

- **Run 2's loss** was 5 s after its first switch, with the next file being reserved: two writes of
  3.1 and 1.5 s back to back filled the buffer, and frame 203's split finished after the next frame
  had started arriving over it.
- **The card stalls every 17 or 18 frames,** about 90 MB, reservation or not (`stalls.py`). 93 stalls
  with no reservation running took 2.4 s beyond a normal write at the median and 3.2 at most.
  Five came during a reservation: 2.4, 2.8, 2.9, 4.1 and 4.1. This comparison was thought of after
  seeing run 2.
- With neither stall nor reservation a frame takes about 0.26 s; reserving, about 0.35.
- Every switch found its file ready.

**Theory.** Reserving makes a stall longer when they coincide, and there was room for the stall alone
but not for both. Two of five against none of 93 is what there is for it. *Would decide it:* the
same run with no reservation at the stall, and one that reserves throughout.

**Did reserving bring the stalls on?** Three of the five were on the card's own schedule, and the
schedule put one at frame 199, one frame after the first switch, in every run. Two were early: frame
3 of run 3, and frame 597 of run 2, 10 after the last. One came early with no reservation, frame 475 of
run 3. Not settled.

**The next run,** written before it: `rollover-quiet`, three times. The same load, but the next file is reserved
only once the card has stalled and the buffer is empty again (Seth), so none is due for about 17
frames.

- **If they only coincided,** no reservation meets a stall, no frame is lost, and the stalls keep their
  17-18 frames.
- **If reserving brings a stall on,** stalls turn up during or just after the reservations, ahead of
  schedule.
- **It says nothing about** frames over 5 MB.

**Observed, three `rollover-quiet` runs** (d70087f).
- 1800 frames written; none dropped, none overrun. The buffer still filled once, in run 2, and the
  encoder waited 0.18 s.
- **Four of the nine reservations met a stall, 2 to 5 frames after they started,** when none was due. The
  card's own schedule carried on around it: the next came where it would have anyway.
- None of the four added to a scheduled stall: 2.6 s beyond a normal write at the median, 2.8 at most,
  against 2.5 and 2.9 for the 98 others.
- In all three runs the third reservation's stall was at frame 414, though it had started at 412, 411
  and 409. The first three runs, with nothing being reserved then, have none there. Not explained.

So reserving does bring on a stall, about half the time, and waiting for a quiet spot keeps it from landing
on top of a scheduled one. Three runs without a lost frame against one lost in three is not yet
evidence that it loses fewer.

**What a loss may be** (Seth, 2026-12-25): some loss is acceptable and can't be ruled out. It has to be
counted, and no frame may be mislabelled.

**Open.** How to keep them apart, or make either smaller. What 6.6 MB frames do: the buffer already
reaches 13.7 MB with 5 MB ones.

**Smaller frames: differences between the colour planes** (Seth's idea; `20261225-planar-diff`, which
has the script). One green plane plus three differences, against four planes at quality 90, each rebuilt
and compared at the same error. 12 stills of map attempt 2, made linear:

| | no noise added | noise for 4,000 electrons at full scale |
|---|---|---|
| differences from the green as captured | 11% bigger | 19% bigger |
| differences from the green as it will be decoded | 9% smaller | 7% smaller |

The second needs each green plane decoded before the next is encoded, and room for it. Demosaicing has made
a still's channels more alike than the sensor's, so the gain on raw planes should be less. 4,000 electrons
is a guess at this sensor, not a figure for it. For comparison, on the board, one still's planes took
4.8 MB at quality 90, 3.9 at 85 and 2.9 at 75 ([p4-jpeg-bench](../p4-jpeg-bench/README.md)).

**Not modelled:** every frame is the same size, where a flight's vary; the padding is not image data.

## 4. Counting losses, and never mislabelling a frame

Some loss can't be ruled out (topic 3). What is saved has to be what it says it is, and what is missing
has to be named (Seth, 2026-12-25).

**How it is done:** each plane carries the sensor's frame number and the pulse it is centred on. A frame exists
once a commit says so, and its commit goes out in front of the next frame's first plane, in the same
write (Seth). Frames overwritten or never split get an entry too.

**The runs,** written before them.

*`commits-overrun`:* the overrun image, 200 frames padded to 7.6 MB, more than the card can take through a stall. The sensor
paints each frame a flat colour that says which it is, so the picture checks the label.
`check_commits.py`.
- **It works** if there are losses; every sensor frame has exactly one entry; one offset between colour and
  label fits every good frame; and every good frame is one colour throughout.
- **It fails** if any frame has no entry, or a good one is mixed or off that offset.
- **It says nothing** if nothing was lost.

*`commits-reset`:* the same image, reset partway through. On the next boot, `RESULT test="last run"` should have
no end record, commits up to a frame or a few before the reset, and nothing from any earlier run.

**Observed.**
- `commits-overrun-1`: 17 of 200 frames were overwritten and said so. All 200 sensor frames had exactly
  one entry. The 181 good frames after the second were each one colour throughout, and one offset fitted them all:
  the colour written two frames before. The first two were black, taken before any colour was
  written, which the terms above had not foreseen.
- `commits-reset-1`: three runs cut short at about 45 s. Each time the next boot found no end record, and
  commits up to the last or second-last frame that the console had said was written. The next file, reserved over older
  recordings and not yet started, read as empty.

**Not established.** The entry for a frame that is never split: none was in this run. A power cut, which can
lose what the card itself had not finished; these were resets with the card powered throughout.

## 5. Where the light says the pulse is

The PPS LED goes off at the pulse, by our reading of the board. Rows read after that lose its light, so
its edge in the picture is the pulse, without any of our stamps (Seth's test).

**Question.** Is a row read every line time, 26.290 us, and is the middle row on the pulse?

**The run,** written before it: `led-sweep`. The lock point is stepped from -32 to +32 ms in 4 ms steps, 30 frames
each, in a shuffled order, at 5 ms exposure. Offset is the capture's middle less the pulse. Expected,
with the light seen on something across the frame: the edge at row 1296 - offset / 26.290 us of 2592, so 38.04
rows a millisecond, and the 68.1 ms readout with it.

- **The slope** is the row time. Anything but 38.0 rows a ms means the readout is not 2592 line times.
- **The intercept** is the stamp's fixed error, plus how fast the LED goes out.
- **It says nothing** if no surface shows the LED's light. The LED itself still gives one point: the
  offset at which it goes out against the row it is on.

**Not modelled:** the exposure makes the edge a ramp 190 rows tall. Other lights, and the mains' bands.

**Observed, `led-sweep-1`** (`led_sweep.py`).
- The LED is lit in the averages at offsets up to 4 ms and out from 8 ms on.
- Its light shows only on things close to it: 152 blocks, all in rows 904-1240 of 2592.
- Fitted over those: 25.1 +/- 0.6 us a row, and the middle row read 1.92 +/- 0.13 ms after the light goes out
  at offset 0. With the row time held at 26.29, 2.16 ms, where 2.50 was expected.

**Observed, mains bands** (Seth's idea; `mains_bands.py` on frames 003, 005 and 020 of
`pps-lock-cold-start`, under the room lights). Bands every 316.5 rows at the median over nine fits: 26.33 us a
row for mains at 60 Hz, from 26.21 to 26.43. The mains frequency was not measured; 0.02 Hz off would be 0.01 us.
The three frames were taken for something else, and the hands in them moved.

**So far.** The mains bands agree with a row every line time, 26.290 us, to 0.2%, and so with a readout of
68.1 ms. That reference is none of the sensor's, the P4's or the PPS. The sweep's 25.1 is two of
its own errors away from that, on a narrow strip of rows with one or two offsets on each block's ramp; it is the weaker measurement.

**Not established.** Whether the middle is on the pulse to better than about half a millisecond. The 0.34 ms
left over could be the light going out late, the frame-end stamp, or the fit. *Would decide it:* the same sweep in
0.5 ms steps over the range where the light goes out, with something pale filling the frame's height near the LED.

**The next run,** written before it: `led-sweep-2`, the same scene and steps at 20 ms exposure (760 lines), for four times the
light. The edge is then a ramp 760 rows tall, with about five offsets on each block's.

- **It is better** if blocks over more of the frame's height pass the same threshold, and the row time's error
  comes down from 0.6 us.
- **Expected:** 26.3 us a row, as the mains bands say, and the middle row read 9.99 ms after the pulse at offset 0.
- **If the row time is again near 25,** the fault is in the sweep or its fit, since the bands say otherwise.
- **It says nothing** if the room is lit, or the scene has moved.

**Observed, `led-sweep-2`.** 338 blocks passed, from 152, over rows 712-1336.
- **The middle row is read 10.04 +/- 0.06 ms after the light goes out** at offset 0, with the row time held at 26.29 us,
  where 9.99 was expected: 0.05 ms apart. Leaving out the fainter blocks gives 9.88 to 10.00. Run 1's 0.34 ms
  is not there.
- **The row time is again low,** 25.2 +/- 0.6 us, and 25.1 +/- 0.3 on the brightest blocks. By the terms above, that is a
  fault in the sweep or its fit. It has not been found; the mains bands remain the figure for the row time.

**So far.** By light, the middle of the capture is on the pulse to about 0.1 ms, which takes the LED to go out
at the pulse and rests on a row time measured another way. The tolerance between pods is 200 us.

## 6. The same with the bus running

One image, driven over CAN from 8c6ba13 on: it is on the bus from boot, reports every second, and records
between a start and a stop. Runs are lists of steps, in `steps/`.

**Observed, `can-smoke`:** 30 and 20 frames, all good, the second start in a second file. The first frame was the second
after the start. The pod answered a start in 5 to 8 ms. Two of its status messages in about 70 arrived with a frame missing, and
it counted two bus errors.

**The repeats,** written before them. The bus carries three more pods' worth of status messages, sent by the
coordinator.
- *`can-rollover`* (`rollover.json`), as `rollover-quiet`: 600 s at 5 MB a frame. The same terms as topic 3, and the
  lock's as topic 1: none outside 200 us once settled.
- *`can-overrun`* (`overrun.json`), as `commits-overrun`: 200 s at 7.6 MB, frames marked. The same terms as topic 4.
- **If they come out as before,** the bus costs nothing that shows. **If there are more losses or a wider lock,** it does.

**Observed, one run of each.**
- `can-rollover-1`: 600 of 600 good, three switches of 9 to 14 ms, one of three reservations meeting a stall. In the status messages the lock
  was within 22 us once settled.
- `can-overrun-1`: 24 of 200 frames overwritten, against 17 without the bus, and all named. The 176 good ones were each
  one colour, at the one offset.
- **Messages were lost only while both ends were sending.** In `can-rollover-1`, 83 of 614 status messages did not arrive whole,
  all while the pod's reports, drifting against the second, passed over the coordinator's at 0.4 s. With them clear of each other, 0 lost in
  about 450. The bridge cannot take a frame in while it sends one. The pods now report in slots from 0.55 s after the pulse.
- The "bus errors" those runs count include every time the pod gave way to another frame, which is no error. From e5ee593 they don't.

## 7. Updating over CAN

There will be no USB on the vehicle. An update must not be able to lose a pod (`20261225-brownout-loop` would have been
one lost).

**How it is done** (`main/base.h` on that branch): the coordinator serves the image and the pod reads it into the slot it isn't running from. A new image is on
trial until it has been up a minute with a bus address and the coordinator's time coming in. A reset before that, or five
minutes without, goes back to the one before. A pod that resets three times running, each within 30 s, boots to the bus alone.

**The tests,** written before them, with the USB there to rescue it:
- *`update-good`:* another good image. **Works** if the pod comes back running it, keeps it, and then records.
- *`update-crash`:* an image that aborts a second after it starts, before the bus. **Works** if the pod comes back by itself on the one before,
  and takes a good update after.
- *`update-mute`:* one that runs and never starts the bus. The same, within about five minutes.
- *`update-cut`:* the coordinator stops serving partway. **Works** if the pod gives up, runs on as it was, and takes a good update after.
- **It fails** if any of them leaves a pod that only USB can reach.

Not among them: the power going during an update, and an image that is kept and goes bad later.

**Observed, one run of each: all four worked.** Each ended with a recording of 20 or 21 frames, all good.
- `update-good`: 152 s to send 739 KB, back on the bus 2 s later on the new image, on trial, and kept at 60 s. It was then sent the
  first image back the same way, and kept that.
- `update-crash`: the image aborted 2.3 s after its boot began. The next boot was the image before, on the bus 4 s after the
  crash.
- `update-mute`: off the bus for 302 s, restarted by the trial's timer, and back on the image before.
- `update-cut`: the pod gave the update up 10 s after the last answer and went on as it was. The good updates since show the slot
  takes another.
- While an image is sent, half or more of the pod's reports are lost, with gaps of up to 15 s: the bridge again.

**Next, written before it:** *`held-back`:* restarted four times, 10 s apart, over the bus; the first comes after a long time up and does not
count (`20261226-three-restarts`, which had three, was not held back). **Works** if the boot after reports itself held back
with the card and camera left alone, refuses a start, takes an update, and records on the new image. `update-*` did not reach this.

**Observed, `held-back`: it worked.** Held back from the third quick restart on, with the card and camera left alone. It refused a start with
"held back after quick resets; restart to try again", took the update in 154 s, kept it after its minute, and recorded 21 good frames.

**Not tested.** The power going during an update. A second pod on the bus. The pod with its USB out: it has been powered and watched
through it in every run.

## 8. What the card's stalls go by

**Theory** (Seth, 2026-12-26): the card has a small fast buffer in front of slower flash, as an SSD may, and stalls when it is full. If so,
a card given time to drain it should stall later, or not at all.

**Observed,** from the runs of topics 3 to 6, all on the one card:

| written | runs | MB between stalls, median | card busy |
|---|---|---|---|
| 0.25 MB/s | 2 of 128 MB | no stall | 2-3% |
| 5 MB/s | 7 of 3,000 MB | 90 in each | 36-39% |
| 7.6 MB/s | 2 of 1,340-1,390 MB | 84 in each | 55-57% |

A frame is the grain of these: 5 or 7.6 MB. So from 5 to 7.6 MB/s it goes mostly by volume, though the card is idle over half the
time at 5. If it drains between frames, it is by little.

**The run,** written before it: `stall-rest` (`steps/stall-rest.json`). 60 MB at 5 MB/s, then 30 s at 0.25, twelve times over, about 810 MB in all.
- **If the stalls go by volume alone,** about nine, as at a steady 5 MB/s.
- **If a rest drains the buffer,** none: no burst reaches 85 MB.
- **In between** if a rest drains part of it.

**Observed, `stall-rest`** (`stall_schedule.py`). By volume alone: the terms' first case.
- Nine stalls on one schedule, 85 to 93 MB apart: at 31, 118, 203, 296, 384, 467, 556, 644 and 731 MB. The rests moved none of them. A
  tenth, at 674 MB, was off it.
- **It is about 2.8 s of work each time, or 1.2 to 1.3, and is done only as data is written.** The one at 467 MB fell in a rest, and came as 2.8 s spread over 16
  small frames.
- **The slow runs have it too.** `led-sweep-1`, at 0.25 MB/s, shows 2.8 s over 17 frames at 7 MB and 2.9 s at 94. No one write passed
  1 s, which is why the table above has none.

So the buffer that drains with time is not what this card shows. A fast buffer emptied when it is full, and only then, still fits.
What the card is doing is not known.

**What follows from it.**
- A pause does not help, and the next stall can be told from what has been written since the last.
- The memory buffer has to hold what arrives in 2.8 s, and it holds 13.7 MB at most: frames of up to about 4.9 MB. The largest flight still
  came to 6.6 (topic 3).

**Not established:** any of it on another card, or whether it changes as this one fills or wears.
