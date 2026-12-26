# p4-campod-bench -- the campod capture path on the ESP32-P4-DevKit, end to end

Part of the ESP32-P4 campod exploration (coordinator#824). The IMX708 at full resolution, one
frame a second, each frame split into its four Bayer planes at 8 bits, encoded as grayscale
JPEGs by the hardware encoder, and written to the SD card as one preallocated stream. It joins
`../p4-imx708-bench` (the camera) and `../p4-jpeg-bench` (planes, JPEG, ring, stream). The
board's wiring, the register partition and what it took to get frames are in
`../p4-imx708-bench/README.md`. The card's power cycle, the SD DMA burst and the stream format
are in `../p4-sd-bench` and `../p4-jpeg-bench`.

## What it does

It is driven over CAN ("On the bus", below), and records only between a start and a stop.

1. Joins the bus, before anything that can fail.
2. Mounts the card, at SDR50 or, failing that, at high speed, with the 16-beat SD DMA burst. After
   any reset but a power-on it power-cycles the card first ("The card's power", below).
3. Software-resets the sensor and writes the register partition (`make_regs.py` in
   `../p4-imx708-bench`, flashed at 0x3F0000). It then sets the controls: frame length
   38,037 lines (one second: a line is 15648 pixel clocks at 595.2 MHz, 26.29 us), exposure 38 lines
   (1 ms), no test pattern.
4. Allocates one RAW10 frame buffer (14.9 MB), one plane buffer (3 MB), and a ring of encoded
   planes in the rest (14.9 MB).
5. Runs the camera from then on, held on the PPS, and reserves the first recording's file.
6. On a start, once the time is known: for each frame end, one core splits the four planes
   (each pixel's top 8 bits, the RAW10 group's high bytes) and encodes them into
   the ring. A task on the other core writes them to `p4cap/<stream id>.p4s`: the stream format in
   `../p4-jpeg-bench/README.md`, read back by its `split_stream.py`.

One frame buffer is enough because at one frame a second the sensor sends a frame's 2592 lines
in about 68 ms and is then silent. The four planes have to be out of the buffer before the next
frame starts arriving, about 932 ms after this one ended. A frame whose split finishes later is
*overwritten*, and one that ends while another is still being handled is *never split*. Neither is saved
as a frame, and both are named in the stream ("Commits", in the stream format).

## On the bus

A DroneCAN node (`main/pod_node.c`) at 250 kbit/s, on libcanard. The Dockerfile fetches that and the standard messages
at pinned commits. Its two messages of its own are in [`dsdl/campod`](dsdl/campod). The coordinator's side is
[`pod_bus.py`](../p4-bench/pod_bus.py).

- **Address:** the coordinator hands one out, by the chip's own ID (its MAC), which is in every recording too.
- **The time:** `dronecan.protocol.GlobalTime` says which second a pulse was. Every frame is labelled with its UTC
  second, and with the pulse counted from boot.
- **Start and stop** (`campod.Capture`): a start means record as soon as you can, which needs the time. It names the
  recording. A name already on the card is carried on in the next free file.
- **Settings** (`param.GetSet`): `exposure_lines`, `lock_offset_us`, `jpeg_quality`, and for testing `test_plane_bytes` and
  `test_mark_frames`. They last until a restart.
- **Reports** (`campod.PodStatus`, with `NodeStatus`): once a second, 0.55 s or more after the pulse, in a slot by address. The
  coordinator sends the time at 0.4 s; its bridge can't take a frame in while it sends one.
- **Updates** (`file.BeginFirmwareUpdate`): into the image slot that isn't running, and on trial until kept. A pod that keeps
  resetting starts the bus and nothing else. [`main/base.h`](main/base.h) has the rules, and
  [the ledger](../p4-bench/experiments.md) the tests, topic 7.

`test/test_pod_node.py` runs two of these nodes against pydronecan on one bus of pipes; the image build runs it.

## The files

A recording is one or more files of 1,006,632,960 bytes, `<stream id>.p4s`, `<stream id>-1.p4s` and on. Each is reserved whole
before it is written, as `next.p4s`: while the pod is idle, or in the background of a recording once the card
has stalled and the buffer is empty again. Switching takes about 10 ms. What was tried is in
[the ledger](../p4-bench/experiments.md), topic 3.

## Measured

2026-12-20, rev-lt3 image sha256 a916cb9b..., SanDisk Extreme 256 GB at high
speed (40 MHz; it fails SDR50 tuning), the camera in a dark room, exposure 42 ms, analog gain
112, digital gain 1x:

`frames=120 dropped=0 overrun=0 written=120 fps=1.000 compute_ms_mean=605.6
compute_ms_max=607.9 split_done_ms_max=587 write_ms_mean=34.6 write_ms_max=50.2
bytes_per_frame=141588`

The capture path holds one frame a second with the split done 587 ms after a frame ends,
inside the 932 ms window. The scene was dark, so a frame came to 141 KB and the writes say
nothing about a lit scene's. `../p4-jpeg-bench` measured those, with a still's planes at
4.8 MB a frame. Sensor planes will be larger than a still's. When there is a lit scene, this bench is to be
rerun for the write side, not extrapolated from those.

Lit, at the campods' exposure (2026-12-20, daylight indoors, the camera by a keyboard; shutter
pinned at 1 ms, analog gain set each frame from the last one's green median, aimed at 256):

`frames=120 dropped=0 overrun=0 written=120 fps=1.000 compute_ms_mean=517.3
compute_ms_max=638.4 split_done_ms_max=567 write_ms_mean=160.0 write_ms_max=191.4
bytes_per_frame=1172869`

The gain ran to its maximum (16x) with a green median of 154 at the end: indoors at 1 ms is
darker than the aim. Writes, on the SanDisk at 40 MHz, had a median of 163 ms and never went
over 1 s. The scene is an out-of-focus close-up, so 1.17 MB a frame is likely low for an
aerial scene. The 4.8 MB a frame of a campod still in `../p4-jpeg-bench` is the better guide
to frame size. One boot before this run reset on a brownout at card power-on.

![Frame 119 of the lit run: the camera looking at its own board](first-frame.jpg)

Frame 119 of that lit run, read back off the card: `split_stream.py` on `p4cap/run.p4s` (end
record, 120 frames, 480 planes of 2304x1296), then the four 8-bit planes demosaiced on the host
at half resolution (R, mean of the greens, B; grey-world balance; gamma). The camera is looking
at its own Olimex board, out of focus. It is the first image from the camera pipeline, saved
as the pipeline wrote it. Frame 0 is near black: the gain starts at its minimum and rises over
the first frames.

## The card's power

From the board's Rev E files: FET1 switches the card onto the 3.3 V rail that also runs the P4 and
the camera. R11 pulls its gate low, so the card is on from power-up, along with the rail. A card
that an earlier run left at 1.8 V doesn't answer after a warm reset, so there the firmware switches
it off for a second and on again.

Switching on connects C17, 47 uF and empty, to a rail with about 85 uF. The P4's brownout detector
resets it at about 2.6 V, and the reset runs the same switch-on again.

- **Power-on:** the card is left alone.
- **Any other reset:** the switch is pulsed for a second by the LEDC, 12.5 ns pulses growing to
  1.25 us, 51 us apart, before it is held on.

## The plane split

The split is most of the compute. Per frame, four planes of 1296 rows, each row picked out of
a RAW10 row (5760 bytes) as 2304 bytes:

| Version | Per frame |
|---|---|
| CPU copies rows in and out of PSRAM through an SRAM line buffer, byte-wise pick | copy in 297 ms, pick 121 ms, copy out 118 ms; compute 623 ms (with timing) |
| AXI GDMA (`esp_async_memcpy`) moves 16 raw rows in and 8 plane rows out per chunk, double-buffered; word-wise pick in C | waiting on rows in 230 ms, pick 137 ms, waiting on rows out 0.4 ms; compute 495 ms |

The DMA version is what the firmware does. It reads every raw row once per plane, both row
parities, so about 60 MB a frame. DMA-ing only the plane's rows would halve that, at the cost
of one transfer per row. A sampled check (every 97th plane pixel against the RAW10 frame) runs
on the first frame and found none wrong.

### Tried and dropped: the pick in PIE vector instructions (2026-12-20)

From the ESP32-P4 TRM v1.0, chapter 4. PIE has 128-bit loads and stores (forced to 16-byte
alignment), unaligned access through `ESP.LD.128.USAR.IP` plus `ESP.SRC.Q`, and zip/unzip at
8/16/32 bits (`ESP.VUNZIPT.8` is three-way). It has no byte shuffle or permute. RAW10's 5-byte
groups therefore went through words. Pass 1 loaded each group's four high bytes as the word at
byte 5g, using two aligned loads and a funnel shift per word, then paired them with
`ESP.VZIP.32` and stored 8 bytes at a time. Pass 2 used `ESP.VUNZIP.8` over the compacted row
to split the even and odd columns. It was correct: no byte differed from the C version over
both columns of a pseudo-random row. But a frame's worth of rows in SRAM took 120.7 ms against
118.5 ms in C, and in the pipeline the pick took 144.5 ms against 136 ms. Reusing each aligned
block for several words saves a few instructions per 16 bytes, not enough to change that.
So the C stays.

Worth trying again if:
- the data stops being 5-byte groups. A sensor mode that sends RAW8 (DT 0x2a) makes the pick
  one `VUNZIP.8` per 32 bytes, and so does any unpacking done elsewhere;
- a later PIE, or another engine, gains a byte shuffle (a table-driven permute handles the
  stride directly);
- the pick becomes the limit. At one frame a second it is 137 of 495 ms, with the split done
  about 570 ms after a frame ends, inside the 932 ms window.

PIE address registers must be x8-x15 or x24-x31: the encodings carry `rs1[4]` and `rs1[2:0]`,
with bit 3 implied. The assembler wants `-march=..._xespv`, which IDF's build already sets.

## Pulling a capture over Ethernet

While the pod isn't recording it serves the card over HTTP on
the board's Ethernet port; while it is, the answer is 503. DELETE a recording's file once it is safe elsewhere. GET a directory for a listing (`name size` a line, directories
with a trailing `/`), GET a file for its bytes. The address comes from DHCP. The request
carries a hostname, `campod-p4-` and the last three bytes of the Ethernet MAC, so the
network's DHCP server can put the board in DNS:

```sh
curl http://campod-p4-e2e56b/p4cap/                      # run.p4s 1006632960, for a recording named run
curl -o run.p4s http://campod-p4-e2e56b/p4cap/run.p4s
python3 ../p4-jpeg-bench/split_stream.py run.p4s planes/
```

Ethernet is set up as in Olimex's own example for this board: the P4's EMAC with IDF's
default pins (MDC 31, MDIO 52, RMII reference clock in on GPIO50), and the IP101GRR PHY at
address 1 with reset on GPIO51, through IDF's generic 802.3 PHY driver. lwIP's TCP send and
receive windows are 64 KB. The network stack takes the image from 476 KB to 707 KB.

2026-12-20, PNY Elite-X at SDR50, the board on the bench network: it got 10.0.2.38, and
`campod-p4-e2e56b.local.symmatree.com` resolved to it. The whole 1,006,632,960-byte stream
file came over in 88 s, 11.4 MB/s (91.5 Mbit/s on a 100 Mbit link). `split_stream.py` on the
copy found the end record and all 120 frames. That pull predates stream-aware serving (below): it
sent the whole preallocated file, most of it empty space past the end record.

A stream (`.p4s`) is served by its records rather than as a file:

```sh
curl -o run.p4s http://campod-p4-e2e56b/p4cap/run.p4s       # only up to the end record
curl http://campod-p4-e2e56b/p4cap/run/                     # 000_R.jpg 41592 ... one plane a line
curl -o 012_R.jpg http://campod-p4-e2e56b/p4cap/run/012_R.jpg
```

The server walks the stream's plane headers the way `split_stream.py` does. It stops at the end
record, or at the first record that isn't the next plane in order, and sends the file only up
to there. `run/` is a view of the stream, not a directory on the card: a listing of its planes,
each one served straight from the stream. Checked off the board, with the walker compiled
natively and run on the stream pulled above: its end came to 64,109,056 bytes (the end record
included, against 1,006,632,960 sent before), and every one of the 480 planes it found matched
`split_stream.py`'s output byte for byte.

The capture before it, with the camera turned away from the bench: `frames=120 dropped=0
overrun=0 fps=1.000 compute_ms_mean=513.8 write_ms_mean=57.5 write_ms_max=477.7
bytes_per_frame=532695`, gain at its 16x maximum, green median 72.

## Locked to the PPS

The middle of each capture is held on the PPS (coordinator#1031). The IMX708 has no trigger
input, so the loop moves the frames by changing the frame length.

- **What is on the pulse:** the middle of the capture time, from the first row's exposure
  starting to the last row's readout ending. With 2592 rows and a 38-line exposure that is 1315
  lines, 34.6 ms, before the frame's end.
- **Stamps:** the MCPWM capture timer, one counter for both. The PPS edge (GPIO21, falling)
  latches it in hardware; a frame's end latches it as the first act of the CSI DMA's done
  interrupt. Both are divided by the last good second, so the P4's own clock drops out.
- **The loop** (`main/pps_lock.c`): a PI controller on the capture's offset from the nearest
  pulse, running in a task of its own above the split and the writer. The integral term is the
  module crystal's offset. A frame-length write takes effect three frames later
  ([p4-pps-bench](../p4-pps-bench/README.md)), and the gains are low for that. Lengths are whole
  lines, 26.3 us; the remainder is carried to the next frame.
- **Getting there:** an offset over 1 ms is taken out by one frame, shortened by up to 0.28 s or
  lengthened by up to 0.72. The split still fits the shortest.
- **The record:** each frame's offset, pulse and frame length go in the log as `lock` lines, and
  the `frame` lines carry the `sensor_frame` they match.

Measured (2026-12-25, PNY Elite-X at SDR50, a dark scene, 240 KB a frame): 240 frames with none
dropped or overrun. The first frame was 230 ms off the pulse, and one jump put the sixth inside
200 us. From ten frames later, 225 frames had none outside it: rms 9.2 us, worst 36.5. The last 101
had a mean of 0.1 us and a worst of 16.6.

`test/test_pps_lock.c` runs the loop against a simulated sensor with the measured delay, drift
and scatter; the image build runs it.

## The log

The run's log is in the stream, not in a file of its own. A second file would be a second
write pattern on the card: small writes elsewhere, and the same tail sector rewritten on
every flush. That is the scattered writing that made four files a frame slow in
`../p4-jpeg-bench`.

- **Lines:** `t=<us since boot> <text>`, collected in RAM. Every `RESULT` line goes into the log, plus:
  - at boot: the reset reason by name, the firmware's ELF hash, the IDF version and the chip
    revision;
  - at a start: the board's ID and every setting;
  - per frame: its end time, when its split was done, compute and ring-wait times, the gain
    code, the green median, the four plane sizes, the losses so far, and the lock's offset;
  - per frame written: its write time and the ring's fill;
  - at the end: the totals and any failure.
- **Records:** the writer task writes them into the stream as P4LG records (the format is in
  `../p4-jpeg-bench/README.md`), so they land in order with the planes. The boot and setup
  lines are in the first record of the first recording since. After that, a record
  at most every 5 s, and a last one before the end record.
- **Reading it:** `split_stream.py` writes it to `<stem>_log.txt`, and the server serves it as
  `p4cap/run/log.txt` and lists it in `p4cap/run/`.
- **Overflow:** lines that don't fit the 16 KB buffer before the next flush are counted, not
  written.

Measured (2026-12-21, PNY Elite-X at SDR50): 120 frames, unchanged at 1.000 fps with none
dropped or overrun. The firmware read its own stream back after closing it: 480 planes, 24 log
records, 28 KB of log text, no lines dropped. The first record held the boot and setup lines.
One of those showed the boot before the run had reset on a brownout: the reset reason is the
first thing the log says, which is why it's there.
