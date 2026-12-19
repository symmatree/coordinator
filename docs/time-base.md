# The shared time base

How the campods and the coordinator agree on when something happened, and what that
agreement is and is not. The hardware that distributes the signal is
[rekon10/central-hub.md](rekon10/central-hub.md) under "PPS"; this is what the software
does with it.

## What it is for

Three things, in the operator's order of priority:

1. **Images start at the same time** across the four campods' cameras.
2. **Know where the vehicle was** when they did -- ideally at that instant, at minimum a
   pose either side of it.
3. **Place an image in time** well enough to use SfM refined against the FC trajectory
   as a prior.

Absolute UTC is **not** on that list. It is wanted loosely -- "I flew that this morning",
sun angle for a date and time of day -- and nothing requires it to be precise. This
matters because it is what makes the design simple: the alignment lives in *differences*,
and absolute time is a label applied to them.

## The base is the chip, not a clock

A DS3234 on the hub board emits 1 Hz. It is buffered and fanned out, one leg per
consumer: the coordinator, the FC, and one per pod. Every consumer sees the same physical
edge within nanoseconds of wire delay.

**That is why the absolute phase does not matter.** Whatever is wrong about when the edge
happened is identically wrong for everyone, and inter-camera alignment is a difference, so
it cancels. With NTP instead, each device's clock error is independent and the errors add
-- and over a USB gadget link with asymmetric delay the error is not small. This is the
reason the circuit exists; it is not an optimisation of something NTP could do.

The campods have no SPI connection to the chip and get no RTC from it. Wire for phase,
network for the second.

## chrony's reference is the chip, never UTC

One chip generates both the seconds label and the edge, so the two cannot disagree.
`coord-rtc feed` samples the chip at its seconds rollover -- the same instant as the
falling edge -- and reports *the chip's* time over a SOCK refclock. chrony's reference and
the pulse it is locked to are therefore the same clock and agree by construction.

**The sample is the pulse plus a label.** The rollover does not have to be hunted for: the
falling edge *is* it, `pps-gpio` is configured `assert_falling_edge=1`, and the kernel
timestamps it. So the feed waits for an assert on `/dev/pps0`, reads the seconds register
once, and reports that second as having begun at the kernel's timestamp. The instant costs
nothing and is good to microseconds; noticing the edge late is harmless, because the
timestamp is not ours. The one thing that is not harmless is reading the label *after the
next* rollover, which would pair a timestamp with the wrong second -- so a read that
misses its window is dropped rather than sent.

Without an edge there is no sample, and the feed says so rather than sending the chip's
label on its own -- that would leave the second ambiguous, which is the error this cannot
absorb. There is no second path: a chip reachable over SPI whose 1 Hz is not reaching
GPIO24 is not a state the board has, since both come off the same distribution board.

**What the sample rate is for.** The chip's contribution is one integer -- which second it
is -- and sampling it faster does not sharpen that. What a faster rate buys is cold start:
chrony will not select a refclock it has not characterised across several samples, so at
the 64 s period this used to run, a boot spent minutes with no usable time even though the
pulse was arriving cleanly the whole while. The pods are behind it, taking the second over
the gadget link, so the coordinator's convergence is the front of their queue too.

**Measured on the coordinator, cold boot, with `poll 2` and the pulse pacing the feed.**
chronyd started at 06:46:55.17 and selected a source at 06:47:10.18 -- **15.0 s**, and the
`Can't synchronise: no selectable sources` that a slower feed produced does not appear at
all. The feed's first sample landed 0.58 s after its unit started.

The steady state a minute later, which is the division of labour this is built for:

```
#- DS32   poll 2  reach 377  lastrx 2-4   +381ns      +/-  10us
#* PPS    poll 2  reach 377  lastrx 1-5   +317ns      +/- 1.5us
Reference ID : 50505300 (PPS)    System time : 244 ns fast    RMS offset : 915 ns
```

The **pulse** is the selected source and steers the clock; the **chip** is reachable and
supplies the second but is excluded from combining, its 10 us dispersion being no use
against the pulse's 1.5. `reach 377` on both is the point of `poll 2`: every poll yields a
filtered sample. At `poll 0` the chip's register read `4 -> 20 -> 100 -> 1`.

And the model keeps tightening after the first sync, which is what the 64-sample
regression window is for -- one minute apart, same boot:

| | NP | Span | Freq Skew | Std Dev |
|---|---|---|---|---|
| DS32 | 5 -> 10 | 15 -> 36 s | 1.702 -> 0.052 ppm | 1683 -> 368 ns |
| PPS | 4 -> 7 | 12 -> 23 s | 3.794 -> 0.079 ppm | 1102 -> 205 ns |

**`poll 2` on a 1 Hz feed, because four samples per poll is the real constraint.** A
refclock's filter refuses to produce a filtered sample below a minimum of four
(`SPF_CreateInstance(MIN(filter_length, 4), ...)` in chrony's `refclock.c`, and
`select_samples()` returning 0 under `min_samples` in `samplefilt.c`), and a poll that
produces nothing shifts a zero into the source's reach register. That minimum is normally
hidden because `filter_length` gets clamped to what one poll can hold -- but only for
drivers with a poll function, and `RCL_SOCK_driver`'s is `NULL`, so a SOCK refclock keeps
the default 64 and the minimum stays 4. `RCL_PPS_driver` has one, which is why the PPS
line's filter is clamped to exactly the four pulses a 4 s poll collects.

So the shortest poll a 1 Hz source can fill is 4 s. At `poll 0` the chip's source sat at
reach `4 -> 20 -> 100 -> 1`, a single bit marching, while the pulse sat at `377`. The feed
is paced by the pulse rather than by a configured period, so this rate follows from the
signal rather than from two ends being kept in step by hand.

```
makestep 1 -1
refclock SOCK /run/chrony.ds3234.sock refid DS32 precision 1e-5 poll 2 maxdispersion 0.1
refclock PPS  /dev/pps0 refid PPS lock DS32 precision 1e-7 poll 2
```

**A chip write over 1 s is a step, everywhere.** `makestep 1 -1` steps any offset over
1 s at any time, so the clock jumps to the corrected chip rather than crawling to it. A
locked PPS takes an edge only while the chip source's error is under 0.4 s
(`PPS_LOCK_LIMIT`, `refclock.c`), and that error carries a moving average of the chip
filter's variance which moves `dof/(dof+50)` per poll (`samplefilt.c`). A poll straddling a
write puts hundreds of s^2 into that average: after the 61 s correction on 2026-12-05 the
PPS refused every edge for minutes, and `makestep` does not reset the average.
`maxdispersion 0.1` drops such a poll before it reaches the average; a normal poll is
about 10 us (coordinator#860).

**That is the whole of `chrony.conf` on the coordinator, not a drop-in.** Debian's file
declares `pool 2.debian.pool.ntp.org`, `sourcedir /run/chrony-dhcp` and
`sourcedir /etc/chrony/sources.d` -- three ways an upstream server arrives -- and a
`conf.d` drop-in can only add directives, never un-declare them. Upstream NTP here would
be a second seconds source competing with the chip the pulse is locked to, which is the
one thing this arrangement is built to avoid. It also carries `local stratum 10`, so the
coordinator still answers the pods before the chip has an epoch: a second that is the same
for all of them is worth more than no answer, since what they need from it is which second
it is and their phase comes off the wire.

**The pods take the second from the coordinator and the phase off their own leg** --
`server <coordinator> minpoll 0 maxpoll 2` plus an unlocked `refclock PPS /dev/pps0 ...
prefer`.
Unlocked because there is nothing to lock to: a pod has no SPI connection to the chip. A
PPS refclock with no lock is used once chrony is synchronised with root distance under
0.5 s, and root distance only falls when an NTP sample lands, so the poll is 1-4 s rather
than chrony's default 64 s.

**Measured, 2026-11-07 flight boot, at the default 64 s poll.** All five devices powered
on together. The coordinator selected its PPS at 20:49:27, 14 s after its first sample,
correcting a 0.855 s offset. The pods' first NTP samples landed at 20:49:29-31; after the
startup burst their root distance grew between polls to 3.1-14.2 s. se and sw fell under
0.5 s at the 20:50:47 poll and selected PPS at 20:51:09 and 20:51:15. ne and nw stayed at
0.69-2.2 s and had not selected PPS when capture ended at 20:54. On the 19:20 bench boot,
with the coordinator already up, all four pods had PPS 7 s after their first NTP sample.

**Measured, 2026-11-11 12:06 bench boot, at the 1-4 s poll and without `prefer`.** campod-sw
selected PPS 16 s after its first NTP sample. campod-ne selected the server instead and
kept it for 35 minutes: its PPS was reachable throughout (reach 377, 1.5 us std dev, the
clock within 36 us of the edge in its ppstest record) and marked `-`, carrying a bound of
+/-8.7 ms at 12:26 that shrank about 15 us/s, against the server's +/-150-265 us. Nothing
in chronyd's journal between the boot step and "Selected source PPS" at 2093 s. With
`prefer`, a PPS that passes the falseticker check is selected regardless of that bound
(chrony 4.6.1 `sources.c`); `log refclocks` records each sample's dispersion, which is
what would say where the bound came from.

**Reporting UTC there instead breaks it, and silently.** The reference would be a
different clock from the pulse, and their difference -- the chip's arbitrary phase against
the UTC second -- drifts at the chip's +/-2 ppm. From chrony's `refclock.c`, a locked PPS
whose offset disagrees with its reference by more than `PPS_LOCK_LIMIT` (0.4 s) has every
pulse discarded, and 0.4 s at 2 ppm is about 55 hours. It would work for two days and then
stop, with chrony reporting nothing wrong. A static chrony `offset` standing in for the pulse's phase fails the
same way: the phase drifts, so the offset expires on the same timescale.

A PPS refclock also cannot stand alone: with no lock it is discarded unless chrony is
already synchronised with root distance under `0.5/rate`, and the offset is folded into
`[-0.5/rate, 0.5/rate)`, so it structurally cannot supply *which* second.

## The FC sets the chip, while disarmed

The FC's GPS-derived time is the only thing on the vehicle that knows the time of day, so
it sets the chip; the chip then sets chrony. `should_set_chip(no_epoch, chip_error, is_armed)`
holds the whole rule:

| | |
|---|---|
| armed | never, whatever the error |
| no FC sample | never -- nothing else knows the time of day |
| chip has no epoch | always; there is no phase worth protecting yet |
| otherwise | only when off by more than 1 s + 0.002 x the FC's uptime |

The chip has to agree with the FC to the second, not follow it. The label is for the
pods' common time base; reconciling with the FC is done afterwards from the messages
stamped in each time base (`fc_time.jsonl`, `timesync.jsonl`, the FC's `CAM` rows). Each
correction re-phases the pulse.

The FC's UTC is its boot clock plus a stored offset (`rtc_shift`, below). `AP_GPS` offers
its time on every update with a 3D fix, and `AP_RTC::set_utc_usec` takes an offer only
while disarmed and only if it moves the offset forward ("can't allow time to go backwards,
ever"). Which way the FC's oscillator is wrong therefore decides what its UTC does:

- **A fast oscillator** makes every later offer a smaller offset, so the offset is set
  once, in the first moments of the fix, and the FC's UTC drifts from then on at the
  oscillator's error. The current FC, fitted 2026-11-23, runs +1684 ppm against GPS;
  2026-11-29-autotune's log has `RTC` rows, written whenever the offset changes, only
  between 7.4 and 8.4 s, then none for the remaining 657 s.
- **A slow oscillator** makes every offer a larger offset, so the FC's UTC follows GPS
  while disarmed and freezes at arming. The board before ran -148 to -329 ppm; 2026-11-07's
  log has 44 `RTC` rows through the disarmed time, ending 10 s before arming.

Armed, either FC's UTC drifts at its oscillator's error, and a fast one drifts from its
first fix on (`analysis/time-sync.ipynb` has the rates per flight). A disagreement inside
0.002 x the FC's uptime may be that drift and is left alone; one outside it is a chip that
lost its time or an FC with a new time of day. The 1 s floor covers the measurement. At a
fixed 100 ms the feed chased
the FC, rewriting the chip about once a minute (bench-20261201-accel-pool-1 and -2).
Nothing else forces the threshold: `PPS_LOCK_LIMIT` compares the pulse against the
reference, and the reference is the same chip, so the chip's error against UTC never
enters that comparison.

**The chip's error is measured on `CLOCK_MONOTONIC_RAW`, not on the system clock.** The
system clock follows the chip, so after a write under 1 s chrony slews it toward the new
time at up to 83 ms/s (a larger one is stepped, below). An FC offset taken against the system clock is then stale by that slew, which
reads as chip error on the next pass. Until
[coordinator#593](https://github.com/symmatree/coordinator/issues/593) the router published
the offset against realtime, and with a GPS fix the chip was rewritten every 3-10 s,
mostly by about 0.17 s at a time. The router now publishes UTC minus the raw clock, with
the boot id since the raw clock restarts at boot. `coord-rtc` puts the edge on the raw
clock and times the write on it. Plain `CLOCK_MONOTONIC` would not do: it is slewed along
with realtime.

**After replacing the coin cell, or on a new RTC, set the chip once by hand.** An unset
chip reads `2000-01-01`, so the first GPS fix would write a 26-year correction into it --
a jump of unknown consequence arriving outdoors, immediately before flying. Setting it
once makes that first fix a sub-second correction instead. Not automated: it is one
command per cell.

`coord-rtc systohc` copies the **system clock** into the chip, and on a converged
coordinator there is nothing good to copy: this configuration gives chrony no source but
the chip itself, so an unset chip means an unset system clock. Set the system clock first
(`sudo timedatectl set-time '<UTC>'`), then `sudo coord-rtc systohc`. Seconds of accuracy
is the whole requirement -- the point is to avoid the 26-year jump, and the FC corrects
the rest once it has a fix.

**Why the chip is held on armed or collecting.** pod-link's publisher captures while
`fc_collect` is on: the router writes it from the FC's "collect", which relays a mission's
markers and `coord collect` (coordinator#970). coord-rtc reads the same file the pods act on,
plus the arm flag. A new way to start capture has to go through the FC to that file, or
coord-rtc and the pods will disagree about when capture is on.

**Correcting the chip is coherent, not disruptive.** The write moves the label and the
edge together, and every consumer takes a buffered copy of that edge, so they all step at
the same instant by the same amount -- common-mode, not a divergence. An unreadable arm
flag counts as armed: the only thing it gates is a write that would disturb capture.

## What a re-phase looks like

Writing the seconds register resets the countdown chain, so the edge moves. The datasheet
says nothing about the output's state between the write and the transition that follows, so
the pin can emit a runt pulse, skip a transition, or look normal --
[central-hub.md](rekon10/central-hub.md) has that, and that none of it is visible on the
board.

What the consumers do with it is here:

- `pps-gpio` timestamps a runt as an ordinary assert, so chrony sees an interval that is
  neither 1 s nor a clean step.
- The FC's feedback ISR counts edges, so a runt is an extra `CAM` record and a skipped
  transition is a gap.

Both are benign and both look like faults. Written down so a 0.3 s interval next to a
correction is recognised rather than chased. Not worth optimising the landing instant: the
disturbance is the size of the correction, which is the error being fixed.

## UTC is a label, and where it comes from

`coordinator-mavlink` logs the FC-derived offset to `fc_time.jsonl` per session, against
the realtime clock. Nothing on the device reads it; it is for putting a date on a flight
afterwards. The current value `coord-rtc` reads is the same composition against
`CLOCK_MONOTONIC_RAW` instead (above).

Composing two FC messages is what makes it worth anything:

- **`SYSTEM_TIME`** carries `AP::rtc().get_utc_usec()` alongside `AP_HAL::millis()`, both
  read inside the FC. Note what that means: `rtc_shift = time_utc_usec - micros64()`, so
  the UTC field is the boot clock plus a stored constant. One clock and a constant, not
  two clocks -- it cannot measure the FC's rate, and it is only as good as whatever last
  set the shift.
- **`TIMESYNC`** is a ping-pong in the FC's monotonic clock, where
  `timesync_receive_timestamp_ns()` uses `receive_time_constraint_us()` -- corrected for
  serial transmission at the UART -- and that monotonic clock is the one the dataflash
  stamps `TimeUS` with. The router sends its own requests, so the round trip cancels the
  one-way delay.

Comparing `SYSTEM_TIME`'s UTC against our own receive time instead eats the whole one-way
delay, which is buffering and scheduling rather than the ~100 us of wire time at 1.5
Mbaud.

`BRD_RTC_TYPES` is `1` on this vehicle -- GPS only -- so a MAVLink peer cannot set the
FC's RTC. Worth keeping that way: the FC takes `SYSTEM_TIME` inbound as a *write*
(`handle_system_time_message` calls `set_utc_usec`), and "can't allow time to go
backwards, ever" latches any forward error for that FC boot. If our clock were ever fed in
and read back, the loop would be self-sustaining and would look like a well-synchronised
source. The damage would be a wrong *label*, since nothing in the alignment goes through
UTC.

## The clock at boot

A Pi has no clock that survives a power-off, so a boot starts wherever systemd puts it.
PID 1 sets the clock forward to the latest of its compiled-in epoch and the mtimes of
`/usr/lib/clock-epoch` and `/var/lib/systemd/timesync/clock` (`clock_apply_epoch`,
systemd `src/core/clock-warp.c`), and it does so before fstab is mounted. On these cards
`/var` is its own btrfs subvolume, mounted about 2 s later, so timesyncd's file is never seen
there. `/usr` is mounted by then (PID 1 runs from it), and `stat()` follows a symlink, so
roles/chrony links `/usr/lib/clock-epoch` to `/etc/coord/clock-stamp` on the root subvolume,
which the initramfs mounts. `coord-clock-stamp.service` touches that file after
`chrony-wait.service`, and `coord-clock-stamp.timer` runs it again every 5 minutes, each time
only if chrony reports the clock synchronised. A boot therefore starts at most about 5 minutes
behind its predecessor's power-off -- later than nearly everything the boots before it wrote
-- and chrony steps it forward from there. A boot that never synchronised saves nothing, and
the next starts from the last time one did. The check is the journal's first clock line:
"System time advanced to timestamp on /usr/lib/clock-epoch".

Saving once per boot was not enough. A boot then starts at its predecessor's start, so a
predecessor left powered for 41 hours (2026-12-17 to 19, on wall power) put the next boot 41
hours back, behind all eleven of the pps archives it had written; that boot was the flight,
and the vacuum below deleted its pps records first (coordinator#889).

Without it, every boot started on the same built-in epoch -- "System time advanced to
built-in epoch: Mon 2026-04-13 15:38:05" on every campod boot -- and journald broke on it.
Every boot here ends in a power pull, so journald renames each boot's last file
`*.journal~` at the next start, stamped with the clock at that moment; with no sequence
number, the size-cap vacuum orders those files by that stamp (`vacuum_info_compare`,
`journal-vacuum.c`). With all of them on one epoch, the order was sub-second boot jitter,
and on 2026-12-06 the pps namespace's vacuum deleted the newest boot -- the flight --
before it was collected (coordinator#889).

The saved time orders boots; it is not a clock. Timestamps from before chrony's step still
say nothing about when they were written.

## Recording the edges, at both ends

The FC's clock is free-running, so its edges must be logged -- `CAM1_FEEDBAK_PIN` on pad
S12, with a hardware-captured timestamp. The parameters are below. The coordinator and the pods record theirs
too, with `ppstest` into a dedicated journal namespace.

Recording arrivals that chrony's discipline already implies looks redundant, and is not:
the implication assumes the discipline worked, which is the thing worth checking. What the
pair of records buys:

- **A cross-check on TIMESYNC**, from a route with no link in the measurement path.
- **The FC's clock rate per flight**, fitted over a whole flight's 1 Hz baseline.
  flight-analysis measured that this has to be per-flight: **+313.1 ppm** on 260923 and
  **+241.8 ppm** on 260926, both from dataflash GPS. At 313 ppm a one-shot offset costs
  94 ms over a 300 s flight.
- **A capture's position in FC time by interpolation**, after the fact, even if the live
  discipline misbehaved.
- **The step is visible.** The fractional part of the assert timestamps is constant while
  nothing disturbs the tick, so a re-phase shows as a shift in it. Corrections document
  themselves, and an *unannounced* phase disturbance looks the same.

`LogNamespace=pps` because one line per second is 20-25 MB/day against a journal capped at
200 MB: sharing would crowd out the post-bounce forensic trail the journal is persistent
for (persistent journald,
[coordinator#100](https://github.com/symmatree/coordinator/issues/100)). The namespace has its own 64 MB cap, the same 10 s sync bound, and
`Storage=persistent` restated because a drop-in in `journald.conf.d/` reaches the main
instance only. `coord-sessions package` asks for the namespace by name and the bundle
carries `pps.log`.

On every device, unconditionally. With no leg connected no samples arrive, the second comes
from NTP, and it starts working when a wire goes on.

## The FC leg

The FC takes a buffered copy on servo pad **S12**, bound as a camera feedback input, so
every edge lands in the dataflash with a hardware-captured timestamp beside the EKF state
at that instant. That is what ties a capture to a pose, and it does not go through UTC.

`pps-feedback.param` binds S12 (`CAM1_FEEDBAK_PIN` 61), and
`ardupilot/scripts/pps-feedback-arm.lua` on the FC card arms the pin, which the firmware
otherwise arms only inside `take_picture()`. Mechanism:
[rekon10/ardupilot.md](rekon10/ardupilot.md), "Camera feedback pin".

Which pad, why it is free and what else could take it:
[rekon10/flight-platform.md](rekon10/flight-platform.md). The parameters and what each
means: [rekon10/ardupilot.md](rekon10/ardupilot.md).

## Which clock pairings are strong

flight-analysis, measured on real flights:

| pairing | strength |
|---|---|
| FC `TimeUS` <-> GPS `GWk`/`GMS` (dataflash) | **strong**: 8.7-11.3 ms rms over ~1900 records, slope fittable per flight. The only external anchor. |
| FC `TimeUS` <-> `get_utc_usec()` | tight and tautological -- measures nothing outside the FC |
| campod `wall_ns - boot_ns` | 0.1 ms over 315 s, and uninformative: wall is boot plus a constant |
| campod <-> FC | **+/-0.4 s**, and the campod wall clock was 6.0 s fast against GPS on 260926 |
| FC `CAM` edges <-> each machine's `pps.log` (2026-11-07) | **strong**: `CAM` intervals 27 us sd over 299 edges; every machine's asserts pair one-to-one with them (265-289 per machine). Placing a pod's time on the FC clock through the GPS fit instead was off from this by +57 to +245 ms |

The campod <-> FC row is the loose link by four orders of magnitude, and it is what this
subsystem exists to fix; the `CAM` row is the fix, measured.

A healthy FC RTC agrees with its own GPS to **median +18.7 ms, rms 18.5 ms** over 678
samples -- so even when that route is working it has a ~19 ms floor, which is the accuracy
of the UTC label and not of the alignment.

## What has been measured on this hardware

First tier brought up on the coordinator, 2026-10-11. Card from
`coordinator-pi-20261011.img`; `/dev/spidev0.0`, `0.1` and `/dev/pps0` all present.

Chip as it arrives, nothing ever having written it:

```
control  0x1c  pin=alarm-output rate=8.192kHz osc=running bbsqw=off alarms=none
status   0xc8  osf=set
time     2000-01-01T03:39:38
```

After `enable-pps`, `control 0x00`, and five consecutive edges with no gaps:

```
assert 1791742065.939897924  sequence: 2
assert 1791742066.939905061  sequence: 3
assert 1791742067.939909975  sequence: 4
assert 1791742068.939917168  sequence: 5
assert 1791742069.939929398  sequence: 6
```

Intervals 1.000007137, 1.000004914, 1.000007193, 1.000012230 s. After a reboot the boot
unit configured the chip unattended and edges continued at sequence 24-27.

**What those numbers are not.** The ~7 us/s is the DS3234 against the **Pi's** crystal with
nothing synchronised, and the Pi's is the loose one -- it is a difference between two
oscillators, not a figure for the part. And they were taken on the **rising** edge, which
`pps-gpio` captures by default: on this part that is the half second and the undriven RC
curve. Nothing measured before a reflash carrying `assert_falling_edge=1` can become a
calibration constant.

### After the reflash, on the falling edge

`assert_falling_edge=1` landed on both roles in dotfiles-symm#81 and the coordinator was
reflashed. Two readings, a chrony restart apart:

```
2026-10-15   Reference ID 50505300 (PPS)   stratum 1   system time 33 ns fast
             RMS offset 313 ns   skew 0.028 ppm   update interval 4.0 s
             #- DS32  reach 377  -568ns  +/-   10us      sourcestats 30 samples / 114 s span, 1.3 us stdev
             #* PPS   reach 377  -495ns  +/-  628ns

2026-10-18   Reference ID 50505300 (PPS)   stratum 1   system time 390 ns slow
             RMS offset 2.9 us   179 asserts this boot
             #- DS32  reach 377  -155ns  +/-   10us
             #* PPS   reach 377  -126ns  +/- 1194ns
```

So the lock is routine rather than a one-off, and it survives a reboot: the boot unit
configures the chip unattended and chrony selects PPS without intervention. The pods are
chrony clients of the coordinator over the gadget link -- stratum 2, 15.2 us slow and 16.9
us fast, RMS 31 and 26 us, reach 377 on both.

Capture-side pairing is flight-platform's measurement rather than this layer's: at
`buffer_count=4` all 249 shared seconds pair within 52 us, against a median -76.7 ms at
`buffer_count=1`, because libcamera runs the IPA once per queued application request and a
single buffer let the frame-duration correction stand for every sensor frame in the gap.

### How this fails, which no software reading can diagnose

A DuPont came off the distribution board on 2026-10-18. The symptoms:

```
every DS3234 register    0x00
coord-rtc status time    2000-00-00T00:00:00
/sys/class/pps/pps0      zero asserts for the whole boot
```

**All registers reading `0x00` is the bus, not the chip's contents.** Status reads `0x48`
when the chip is powered, so a zero there is an undriven MISO and carries no information --
`osf=clear` in that state is not evidence about the battery. `2000-00-00` is not a value the
part can hold either: the BCD day and month registers power up to `01`, never `00`, so
all-zero date registers are themselves the tell.

One cause covers both symptoms. With `BBSQW=0` the square wave stops on battery while
timekeeping continues, so losing VCC gives a dead bus *and* zero edges -- and the chip's
time was correct the moment power returned.

**The 1 Hz LED on a spare buffer channel is the discriminator**, and it is the reason to
fit one: "unpowered or not oscillating" and "chip fine, bus broken" are indistinguishable
over SPI, and the LED is driven off SQW through a buffer with no software in the path.
Look at it first.

## Not measured

- **The duty cycle.** That the falling edge is *on* the second follows from the 500 ms
  figure plus an assumption of 50% duty, which the datasheet does not state. The 1 Hz is a
  tap off the same binary divider as the seconds counter, so it is symmetric by
  construction -- an argument from how the part must work, not a citation. Settled on the
  bench by polling the seconds register against the PPS timestamps, or by
  `capture_clear=1` and reading assert-to-clear spacing.
- **Edge slope.** Every figure in the hardware doc is computed from worst-case datasheet
  capacitance. The falling edge is the one worth characterising, since it is the one
  timestamped.
- **Whether the shutters actually fire together.** The campods run libcamera's software
  sync with campod-se pacing (`CAMPOD_SYNC_LEADER` in
  `stacks/campod/campod-camera.container`). The sharpest available instrument is a bright
  LED on a short, sharp edge: the scan-line position of the flash gives simultaneity, and
  its band width against a known illumination time gives the sensor's per-row readout,
  against the 68.1 ms in [campod.md](campod.md), "Rolling shutter".

## Related

- [rekon10/central-hub.md](rekon10/central-hub.md) -- the board, the fan-out, which edge
- [campod.md](campod.md), [flight-data-layout.md](flight-data-layout.md)
- `device-sw/cli/coord-rtc`, `host/ansible/roles/chrony`
