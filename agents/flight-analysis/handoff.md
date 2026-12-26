# Flight analysis: handoff

For whoever is the flight-analysis agent next. This role extracts findings **from what the
vehicle recorded** -- flight dataflash, campod accel and stills, coordinator tlogs and
captures -- and turns them into numbers someone can act on. Distinct from flight-platform
(software that runs on the vehicle) and ground-platform (the cluster-hosted control surface),
both of which have their own handoffs --
[`docs/handoffs/ground-platform-handoff.md`](../../docs/handoffs/ground-platform-handoff.md) here, and
[`agents/flight-platform/handoff.md`](../../agents/flight-platform/handoff.md)

The boundary is not the directory. When a measurement turns out to be impossible because a
field is miscounted or a control is wrong, fixing that is in scope -- several of this role's
PRs have landed in `containers/`. What is *not* in scope is owning the collection path: the
ground platform files flights, the flight platform converges devices, and this role is their
consumer.

This role owns the analysis notebooks and the runner, and their failures. A problem it surfaces
in another layer stays that layer's: camera sync is flight-platform's (it is that software's
mechanism), and the vehicle's magnetic and electrical environment is flight-hardware's. This role
observes, surfaces and confirms with analysis; it does not take those problems on.

## The charge on this file

Keep one running PR for it through a session and update that PR as work lands (Seth,
2026-12-19), so the handoff never waits on the session's end to be written.

Two subtractions keep it honest. When something here becomes a durable fact about the system
it graduates to a real doc -- `docs/flight-data-interpretation.md` is where most of this
role's findings have gone. When it becomes work it becomes an issue. What is left is what
would otherwise be re-learned by collision. **"Where things stand" goes stale fastest** --
treat a date older than a week or two as archaeology and check `origin/main`.

## What we are actually trying to do

**Stills sharp enough to feed ODM.** That is the deliverable; everything else is downstream.
Operator's words: *"I would like to get stills that look like I used to get from the DJI,
which I could feed to odm. Everything else is downstream of that."*

Two consequences that are easy to lose:

**Sharpness is the feature-tracking problem, not a separate one.** ODM must reconstruct poses
from matched features across the collection run before densification matters at all. So "are
the stills sharp" and "can they be tracked" are the same question asked twice, and the second
gates a map. An earlier version of the theory ledger treated them as separate and had it
backwards.

**Envelope control bounds the work.** The goal is not to explain every observation or make
every frame good -- it is to find a region of operating conditions that reliably produces
acceptable results, which is usually enough for the mission and which turns every later
experiment into a narrow diff against that region's edges. *"If we can hover to within a few
cm of drift, I can ignore motion blur and just ask why I can't get sharp stills in hover."*
"Why is this blurry" is unbounded; "is there any configuration in which it is sharp, and
where are that island's edges" terminates.

## What to read, in this order

1. **`analysis/image-quality-experiments.md`** -- the live theory ledger for this role. Open
   topics, each with what has been observed and what would decide it. Nothing in it is marked
   confirmed, deliberately.
2. **`docs/flight-data-interpretation.md`** -- what the recorded data *means*. Clocks, what
   each stream is good for, and a long list of things that would be reasonable to assume and
   are wrong. Most of this role's durable findings live here.
3. **`docs/flight-data-layout.md`** -- where things are on the NAS. Note coordinator#431: the
   collection writes `flights/<flight>` while this doc specifies
   `flights/<platform>/<flight>`, so three flights are currently misfiled and one flight
   exists as two directories.
4. **`mapping/house-model-experiments.md`** -- the process
   model the ledgers follow. Read it for the form: graded tiers, dead theories kept struck
   through with what killed them, a discriminating probe named per theory.
5. **`docs/rekon10/vibration-testing.md`** -- instruments and method for the accel work. Kept
   deliberately free of interpretation; the arguments live in the theory ledger.
6. **`analysis/README.md`** -- index of what each module and notebook does.

## Where things stand (2026-12-19)

**The vehicle** (flight-platform's handoff has the detail): rebuilt after 2026-11-16 with new
motors, a replacement ESC on stock AM32 v2.22, the former backup FC on Copter 4.7.3, a taller GPS
mast, and a TFS20-L rangefinder. The pack rides underslung on the sensor raft
(`docs/rekon10/sensor-raft.md`), and on the current landing gear the airframe sits level at rest.
From 2026-12-13-map-attempt-2 the EKF's height source is GPS (`EK3_SRC1_POSZ` 3, coordinator#949).
A pod carries zero, one or two ADXL345s by flight; the flight's README says which and where, and
gravity says which chip select is which mount (`docs/rekon10/vibration-testing.md`, section 6).

**Open, this role's:**
- coordinator#976: the FC's own vibration spectrum without pod accelerometers. Seth: a
  nice-to-have, since he plans to keep at least the two on campod-sw.

**Intervals.** `flight-analysis-<log>.json` carries the sortie times from the FC's land detector
and three intervals; every other notebook reads them from there (Seth: consume it from the JSON,
not parallel copies). Anything about the flight itself uses `armed` (arm to disarm, or the whole
log if never armed). `collecting` is for the mapping outputs, to keep them to the intended survey
spans and off transit legs (Seth's words): it comes from the `NVF` "collect" rows the FC echoes,
from a mission's markers or, since coordinator#999, a bench's `coord collect`. A log with no
collect start falls back (bench before coordinator#999: whole log; armed, no rows: arm to disarm).
The relay announces itself before the log opens, so an armed relay-era flight with no start cannot
be told from one before the script, and reads as arm to disarm.

**The runner** (`analysis/runner.py`, run by the tiles `tanka/environments/flight-analysis/`
Argo workflow) is how every flight is analysed. A new flight gets it the moment it is collected,
with the workflow's `flight` parameter (`docs/flight-analysis-runner.md`, "One flight, now"); the
nightly, `0 4 * * *` UTC (11 pm Eastern), is the backstop. Runs share one lock, so two never
write the same files at once; before the lock, on 2026-12-06, a manual job alongside the nightly
left two `time-sync` notebooks empty and one output not matching its provenance.
- **What is in the set:** the operator's rule is that every notebook that isn't flight-specific
  runs in it (an autotune analysis, say, would not).
- **Placement:** lancer, 6Gi request, 8Gi limit (tiles#1019). `vibration-spectrogram` peaks at
  5.67 GiB on a 20-minute log; at 4Gi it was killed, and with a 1Gi request it was scheduled onto
  a worker that then ran out of memory (tiles-wk-2, 2026-12-06).
- **A failed notebook fails the run.** The logs are in Loki; tiles `docs/tiles-doctor.md` has the query (`pod` is structured
  metadata).
- **The per-pod notebooks** read `derived/time-sync-fc-map.csv`, and the runner counts it among
  their inputs (tiles#1016).

**Time:** wall time on the coordinator and pods is the DS3234's, near GPS and not GPS. A machine's
timestamp goes to FC time through the PPS edges both sides logged: `analysis/clock_join.py`, run
once per flight by `time-sync.ipynb` into `derived/time-sync-fc-map.csv` (`AGENTS.md`;
`docs/flight-data-interpretation.md`, "Getting to FC time"). What the FC's UTC does depends on
which way its oscillator is wrong (`docs/time-base.md`). On both 2026-12-13 flights one pod's
clock wandered (PPS phase sd 200-270 us) after settling but outside the armed window; inside it
every pod held single-digit microseconds. flight-platform follows that up.

**Camera sync:** since `time-sync` reconciles each client's packets with the leader's sent and
actual frame period, the slow convergence on 2026-12-05 and the 2026-12-06 bench is read as the
leader's frame-period estimate starting off and decaying (coordinator#880, flight-platform's
measurement). On both 2026-12-13 flights the leader started clean and every client sat a median
20-29 us from it over the armed window, at most 0.2 ms.

**2026-12-13-map-attempt-2**, the first automated survey (map-test at 30 m, 3 m/s), and
**2026-12-13-autocal**, the stepped-rotation calibration flown with ne's and nw's lens caps on
(reflown later): each flight's `NOTES.md` has a "Findings (flight-analysis)" section with
provenance. The survey's stills are the sharpest recorded (in-flight medians 2.40-2.66); grouped
by phase, the collection legs had the steadiest rotation and the best tenth percentile, and the
highest VIBE fell in RTL. Its heading agreed with GPS (coordinator#674); RTK fixed 89 s into the
survey with a 0.34 m height step (coordinator#195), on the first flight with GPS height.

**Power:** the analog sensor now matches the PM02D (gain 1.003-1.006 on 2026-12-13) with
`BATT2_*` as fitted in coordinator#883. ESC telemetry `Volt`/`Curr`/`Temp`/`CTot` is unusable
(interpretation doc, `ESC` row; coordinator#877).

**Motors:** one table, `docs/rekon10/ardupilot.md`, "Which motor is which"; one lookup,
`analysis/motors.py`; `AGENTS.md`, "Naming motors". Name motors by corner; front against rear is
the forward-CG split (coordinator#169: 18.8% on 2026-12-05 with two pods, 10.6% on
2026-12-13-map-attempt-2 with four). ESC RPM is bi-directional DShot and good, apart from the
540800 reads at motor release (interpretation doc, `ESC` row), which `flight-analysis` drops from
its RPM statistics (coordinator#977).

**2026-11-07-crash:** a NW motor failure on the climb (RPM per command fell 36%), the first `CAM`
PPS edges in flight, and the flight `time-sync`'s edge map was first tested on. The README has it.

**Links.** The ground record of a flight is both ground tlogs: the ELRS backpack's and, since
coordinator#997, the mLRS one (`ground/mlrs-*.tlog`). The ELRS backpack reaches mavproxy over
wifi, and its tlog having gaps or stopping early is expected (Seth); `flight-analysis`'s links rows
give each tlog's `span_s` so a short one is not read as loss, and count the FC's own frames apart
from forwarded components (coordinator#1002). The mLRS Ranger is a fixed station on the attic
floor, so `link-map` reads mLRS against range and bearing from it (coordinator#1001); `RAD` holds
both radios' reports (interpretation doc, `RAD` row). On 2026-12-13-map-attempt-2 the downlink fell
with range (median -53 dBm at 40-50 m to -65 at 80-100 m; the farthest point was 104 m). By height,
from a hand run and not yet in `link-map`: on both the climb and the descent over the pad it was
weakest from about 6 to 18 m above home and near the ceiling above about 20 m. Seth expected a
height dependence from the house's structure, possibly a conductor at that angle. One flight,
mostly small bins; an observation.

**2026-12-19-calibration** (stepped rotation, then a box flown by hand; nw and se collected, sw
not yet, ne did not fly): the runner ran it, but the pods' PPS edges were lost on the devices
(the pps journal's size cap dropped the flight boot's file first; coordinator#889), so the pods do
not map to FC time and `image-sharpness-vs-motion` / `vibration-spectrogram` did not run. No
fallback mapping was built: Seth, this flight is for the record only. The longest flight yet: 886 s armed, 6153 mAh, lowest loaded 18.63 V. RTK went
from fixed to float about 757 s into the log and stayed float to landing.

**The mapping role** (`agents/mapping/`) covers photogrammetry and the world observations; this
role covers the flight, the capture mechanics and the vehicle.

## What must not be dropped

**Don't name a failed motor from the tlog.** On 2026-11-07 a single glitched ESC sample in the
ground tlog (rear-right "1028 rpm") was reported as the failed motor, and two peers and the
flight README picked it up. The dataflash, read at full rate, pointed to the opposite corner,
front-left, which is where the burn marks were. `docs/flight-data-interpretation.md`, the `ESC`
row, has the pattern.

**`gap_ns` is not a loss detector on its own.** It finds concentrated holes -- the 500 ms
events that corrupt a decay fit -- and is **structurally blind** to loss spread one sample at
a time. On a seven-hour session a drop counter reached 144k, 44 s of dark time and 0.18% of
the session, while `gap_ns` found six gaps over 10 ms all night. Both correct: a discard
extends the next `gap_ns` by ~0.31 ms against a *median* gap of 0.50 ms. "No stalls" is not
"no loss".

**The fitted ADXL rate does not bound loss.** Rate is `(true ODR) x (1 - loss)`, so a constant
loss fraction scales it and leaves it flat. Flatness bounds the *variation*. With no ODR
tolerance in the datasheet there is nothing to compare the absolute against. Corollary:
absolute ADXL rates are emitted-sample rates, so a reported -1.21% is really -1.08%.

**`ovr` cannot classify a short read.** `entries()` returns early when `n < fifoDepth` without
reading `INT_SOURCE`, so `ovr` is false by construction on every short batch -- and a short
read is the normal case at mean n of about 2 into a 32-deep FIFO.

**Blade count is a per-flight fact, and it is three.** Blade-pass is blades x rev, so calling
order 2 blade-pass misplaces a named line by a third of its frequency.
`docs/rekon10/props.md` is the ledger. A two-blade set is on hand and unflown.

**Accelerometer placement is the flight's README, never a label.** A pod carries zero, one or two
ADXL345s by the operator's choice per flight, and `camera` / `arm` are only the reader's names for
the chip selects. The pre-sensor-raft placements on the arms will not return.

**The magnitude constraint determines an ellipsoid, not a full gain matrix.** `|a| = |g|`
gives 9 parameters -- symmetric 3x3 plus bias -- and can never see the package rotation.
Fitting a full 12-parameter model from magnitude data alone is *unidentifiable*, not badly
conditioned: it ran away to 4000 g biases with the matrix shrinking to compensate. Counting
degrees of freedom is necessary and not sufficient.

**Notebooks must not use `matplotlib.use("Agg")`.** It renders into a buffer nobody collects,
so the executed notebook has zero embedded images and a reader gets the prose and none of the
figures. This cost a PR review.

**Report a symptom, not a cause, on someone else's subsystem.** An FC log pull failed with
"nothing answered on `/dev/ttyAMA0`"; two causes were named and both were wrong -- the FC was
answering but still listing, and a registered link discards data requests silently. Identical
symptoms from different causes is the trap.

## How to work here

**Use the standard tools, and report only their outputs.** The runner analyses a flight; a
hand run of a notebook only tests code, on one or two flights, and its numbers are not findings.
On 2026-12-05/06 every result improvised outside them was wrong -- a track misaligned by a
one-off parse, "one frame off" from still numbering, a gyro drift from the check's own method, a
calibration error from a method that could not show one -- while the runner's outputs held. Read
the docs of any system before using it; tiles and coordinator document Loki, the runner and the
time base.

**When something you said turns out wrong, say so first, before the right answer.**

**He decides what to fly. Never phrase analysis as a requirement.** No "what I'd want from
that flight", no wishlists, no next steps aimed at him. State what a measurement would show
and stop. This was the most repeated correction in the session that produced this file, and
the phrasing made the conversation unpleasant for him to come back to.

**Start with a proposal of a first step, get agreement, test it numerically, then go on.** Not
a finished conclusion with the derivation attached. *"You shouldn't be presenting conclusions
and jumping to other ones."*

**Deliver notebooks in accessible folders, not tables in chat or figures in `/tmp`.** And run
them -- a test plan is not testing.

**Nothing is confirmed without his agreement.** "Confirmed" and "evidence" both mean *stop
interrogating this*, and they are his to grant. A thing that happened once in one flight is an
observation. Grade findings, and keep dead theories struck through in the doc rather than
retracting them in chat where the next reader never sees it.

**One PR per conversation topic.** Not per directory, not per the order things were built. A
measurement and the doc that interprets it are one topic. Five PRs in that session should have
been two, and he said so.

**Announce long device operations as they start.** A 1 GB offload ran while he was being told
the data could not be fetched; he merged a PR on the strength of that, and the merge rolled
the pod and killed the transfer. He cannot protect work he does not know exists.

**His statements about his own system are given, not claims to verify.** When he says the FC
is powered, it is powered. Two wrong causes were named for one failure after being told that.

**Ask "to what precision?" before calling something insufficient.** A +/-25 ppm scope was
called inadequate for absolute timing when it is 80-2000x better than every vibration purpose
here. The only thing it cannot do is verify a TCXO datasheet number that nothing needs.

**Peers will be wrong, and so will you -- check before building on it.** One peer's figure was
186M where the truth was 144k, and a careful analysis got built on it. Another's framing was
adopted and then had to be withdrawn. Verify the input when the conclusion depends on it, and
say which part is established versus inferred.

**Do not argue in docs or code comments.** He only finds it in review, days later, and it
reads as trying to have the last word. Say it in conversation.
