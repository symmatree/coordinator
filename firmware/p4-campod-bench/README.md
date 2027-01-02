# p4-campod-bench -- the ESP32-P4 camera pod's firmware

The camera pod (coordinator#824) on the Olimex ESP32-P4-DevKit: an IMX708 at full resolution, one frame a second, each
frame held on the PPS. The board's wiring, the register partition and what it took to get frames are in
`../p4-imx708-bench/README.md`.

## What it does

From power-on, and none of it waiting on the rest, so that a pod with no card or no camera is still on the bus and says so:

1. Joins the CAN bus, and says how it is each second ("On the bus").
2. Joins the network, and serves what is on its card ("Pulling a recording over Ethernet").
3. Software-resets the sensor and writes the register partition (`make_regs.py` in `../p4-imx708-bench`, flashed at
   0x3F0000 once per board), then runs the camera, held on the PPS ("Locked to the PPS"), with a 1 ms shutter.
4. Mounts the card, at SDR50 or, failing that, at high speed, with the 16-beat SD DMA burst. After any reset but a
   power-on it power-cycles the card first ("The card's power").
5. Told to record, and once it knows the time, it splits each frame into its four Bayer planes (each pixel's top 8 bits), encodes them as
   grayscale JPEGs with the hardware encoder, and writes them to the card as one sequential stream ("Recordings").

## On the bus

DroneCAN at 250 kbit/s, on libcanard's C++ API. One message is ours, and the rest are standard, so any DroneCAN tool can read a pod:

- **`campod.Record`** ([`dsdl/campod`](dsdl/campod)), from anyone: what to record as, or an empty name for don't. It is said again every
  second, and a pod acts when it changes. If it stops coming, the last one stands.
- **An address** (`uavcan.protocol.dynamic_node_id.Allocation`): whoever allocates on the bus gives it one, by the chip's own ID.
- **`uavcan.protocol.NodeStatus`** each second, one frame. Its vendor-specific 16 bits are the pod's flags
  ([`main/heartbeat.hpp`](main/heartbeat.hpp)):

  | bit | | on when |
  |---|---|---|
  | 0 | camera | a frame ended in the last second |
  | 1 | PPS | a pulse came in the last second |
  | 2 | time known | it has been told which second a pulse was |
  | 3 | aligned | the last frame's middle was within 200 us of a pulse |
  | 4 | recording | it is recording |
  | 5 | saved | the last image was written to the card, and was within 200 us of its pulse |

  Health is OK with the first four on, and WARNING otherwise. A card that stalls leaves *saved* as it was for a few seconds. Uptime going back shows a restart.
- **`dronecan.protocol.GlobalTime`**, from anyone, says which second the last pulse was. Pulses are counted from there.
- **`uavcan.protocol.GetNodeInfo`** answers with the chip's ID and revision and the firmware's hash.

## Recordings

`p4cap/<name>.p4s`, then `<name>-1.p4s` and on, 1,006,632,960 bytes each. A name already on the card is carried on in the next free
file, so a pod that restarts goes on by itself. A recording started under another name straight after one waits a few seconds
for its file.

- **Every frame carries its UTC second** and its offset from the pulse.
- **A frame is there only once a commit says so,** written in front of the next frame's first plane. One that was lost has a commit
  too, saying which it was and why: overwritten before it was split, never split, or not written.
- **If something fails,** the pod waits 5 s and starts again in a new file, for as long as it is told to record.

The format is in `../p4-jpeg-bench/README.md`, and its `split_stream.py` reads it.

### Reserving the files

Each file is reserved whole before it is written, so that writing is sequential into space that is already there. Frames are not
lost to it: the card pauses for seconds at a time, and the ring holds what arrives meanwhile.

- **When:** at power-on and after a recording, while nothing is being written. During a recording, just after the card has paused and the
  ring has emptied, when the next pause is furthest off; or from halfway through the file, if it has not paused by then.
- **Why 1 GB:** a file lasts about four minutes at 4 MB a frame, and reserving one takes 3 s idle and up to 10 s while recording. Larger
  means fewer switches and longer to reserve. A reset leaves the unused part of the file it was writing taken, until that file is deleted. It is a size that
  works, not the best of several tried.
- **The ring** (14.9 MB) is the right size for this as long as it sometimes fills and frames are not lost. It carries a pause of 2.8 s at up to
  about 4.9 MB a frame, so several larger ones in a row can lose some. Those are named in the recording.

Measured with one card, a PNY Elite-X 64 GB.

## The code

`main/`, in C++ (coordinator#1020). Each module has one job, and its header says what it is:

| module | |
|---|---|
| `camera` | the sensor's registers, the CSI receiver, and the frame buffer |
| `frame_lock` | the PPS and frame-end stamps, the task that runs `pps_lock`, and each frame's label |
| `pps_lock` | the control loop alone |
| `auto_gain` | the next frame's gain from this one's green median |
| `plane_encoder` | splitting a plane out of the frame, and its JPEG |
| `ring` | the memory between the encoder and the card |
| `stream_format` | a file's bytes: headers, commits, and walking them |
| `recorder` | when to record |
| `recording` | one recording: its frames, its writer task, its files |
| `store` | the files on the card, reserved ahead |
| `card` | the card's power, and mounting it |
| `log` | the log's lines, until the writer takes them |
| `web_server` | reading a recording back, over Ethernet |
| `heartbeat` | the flags |
| `can_node` | the pod as a DroneCAN node |
| `can_bus` | that node on the P4's CAN controller |

`pps_lock`, `can_node`, `auto_gain` and `stream_format` have no ESP-IDF in them. `test/run.sh` runs the host tests, in the
image build: `can_node`'s has four pods on one bus with pydronecan. The big buffers are allocated once, before the camera starts.

## Measured

With firmware that recorded 120 frames from power-on.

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

## Pulling a recording over Ethernet

The card is served read-only over HTTP on the board's Ethernet port, except while the pod records, when the answer is 409. GET a directory for a listing (`name size` a line, directories
with a trailing `/`), GET a file for its bytes. The address comes from DHCP. The request
carries a hostname, `campod-p4-` and the last three bytes of the Ethernet MAC, so the
network's DHCP server can put the board in DNS:

```sh
curl http://campod-p4-e2e56b/p4cap/                      # run.p4s 1006632960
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
- **The record:** each recorded frame's offset and frame length are in its `frame` line in the log.
- **The pulse numbers** count from the first edge since boot. `GlobalTime` over CAN ties them to a UTC second.

Measured (2026-12-25, PNY Elite-X at SDR50, a dark scene, 240 KB a frame): 240 frames with none
dropped or overrun. The first frame was 230 ms off the pulse, and one jump put the sixth inside
200 us. From ten frames later, 225 frames had none outside it: rms 9.2 us, worst 36.5. The last 101
had a mean of 0.1 us and a worst of 16.6.

`test/test_pps_lock.c` runs the loop against a simulated sensor with the measured delay, drift
and scatter; the image build runs it.

## The log

Lines of `t=<us since boot> <text>`, collected in RAM and written into the recording every 5 s, in order with the planes. What matters when
nothing is being recorded is on the USB console as well, and waits in RAM for the next recording. It is in the stream and not a file of its own: a
second file would be a second write pattern on the card, the scattered writing that made four files a frame slow in `../p4-jpeg-bench`.
`split_stream.py` writes a recording's log out as `<stem>_log.txt`.
