# p4-jpeg-bench -- per-plane JPEG on the ESP32-P4-DevKit

Part of the ESP32-P4 campod exploration (coordinator#824). Raw RAW10 frames are 14.9 MB, and
this board's SD path wrote them at 8.4-8.6 MB/s sustained (`../p4-sd-bench/README.md`). This
tests storing a full-resolution frame as four grayscale JPEGs, one per Bayer plane (R, Gr,
Gb, B, each 2304x1296), with the P4's hardware JPEG encoder: at 8 bits, geometry not color is
what the stills are for.

## What it does

1. Loads an 8-bit RGGB 4608x2592 mosaic from the `mosaic` flash partition (`make_mosaic.py`),
   or makes a synthetic one if the partition is empty (its sizes mean nothing).
2. **Quality sweep, one frame** (95, 90, 85, 75): each plane split out on the CPU and encoded
   as GRAY; per-plane bytes, split time (and where it goes) and encode time.
3. **Capture against a simulated camera, at quality 90**: frames arrive at a fixed period
   into the one mosaic buffer. One core splits each frame a plane at a time into one plane
   buffer and encodes it into a ring of encoded bytes, which takes the PSRAM left over; a
   task on the other core writes the ring to the SD card at UHS-I SDR50 through FAT. A frame
   is *dropped* if it cannot start before the next one lands, and *overrun* if its last plane
   is not split by then (the next frame would overwrite it). Each phase sets the period, the
   frame count and the writer mode:
   - four files a frame, one JPEG each, each closed with an fsync;
   - one file a frame;
   - one stream for the run, allocated on the card first by writing its last byte.

   The last two use the stream format below. The phases in `PHASES` are what the last run
   used.

Files go in `p4run/` on the card; phase a's are kept (`p4run/a.p4s` for a stream), the rest
deleted at the end. The
card is power-cycled at boot as in `../p4-sd-bench` (VO4 to 3.3 V, then 1 s off with the lines
driven low).

## The stream format

A stream (`.p4s`) is a run of 512-byte-aligned records, every number little-endian uint32:

- **A plane:** a 128-byte header, its JPEG, then zeros to the next 512-byte boundary. The
  header is `P4PL`, then the frame number, the plane (0 R, 1 Gr, 2 Gb, 3 B) and the JPEG's
  length in bytes. Planes come in order: frame 0's R, Gr, Gb, B, then frame 1's. `../p4-campod-bench` adds the
  recording's ID, the sensor's frame number, the pulse and the UTC second; without them, zeros.
- **A commit** (`../p4-campod-bench`): 512 bytes, `P4CM`, the recording's ID, how many entries, and the CRC-32 of the last 448 bytes; then,
  from byte 64, up to seven 64-byte entries, one a frame: status, frame number, sensor frame, pulse, offset from the pulse in us
  (float), the four planes' lengths, exposure in lines, end time in us since boot (int64), the UTC second. **A frame exists once an entry
  says its status is 1, good.** The others say why there is none: 2 overwritten, 3 never split, 4 not written. A frame's
  entry goes out in front of the next frame's first plane, in the same write, and the last with the end record.
- **A log record:** a 128-byte header, its text, then zeros to the next 512-byte boundary. The
  header is `P4LG`, then a sequence number (from 0, one per record), the text's length in
  bytes and the recording's ID, then zeros. The text is lines of `t=<microseconds since boot> <text>`. Log records
  fall between planes, wherever the writer put them; `../p4-campod-bench` writes them.
- **The end:** 512 bytes, `P4EN`, then the number of frames, then zeros. The file goes on
  past it to its preallocated size, and that space can hold an earlier run's records.

Each JPEG is one 2304x1296 Bayer plane, 8-bit grayscale. `split_stream.py` (Python 3, no
dependencies) writes them out one file each:

```sh
python3 split_stream.py a.p4s out/    # out/a_000_R.jpg, out/a_000_Gr.jpg, ...
```

With commits, only frames they call good are written out, and `<stem>_frames.csv` has a row for every
entry, the lost ones included. It writes the log records' text, in order, to `<stem>_log.txt`. It stops at the end record and checks the frame count against it. A stream without one (the
run was cut short) is read up to the first record that is not the next plane in order, with
a warning.

## The test mosaic

From a campod still (4608x2592), on any machine with numpy and Pillow:

```sh
python3 make_mosaic.py campod-se_00000199_20261213T202028_584624Z.jpg mosaic.bin
esptool --chip esp32p4 -p COM4 write-flash 0x400000 mosaic.bin
```

It stays in flash across app flashes. A still is already demosaiced, smoothed and compressed,
so its planes compress better than the sensor's raw output will: sizes from it are a lower
bound. With libjpeg on that still (2026-12-19), the four planes came to 6.6 MB a frame at
quality 95, 4.8 at 90, 3.9 at 85 and 3.0 at 75.

## Build, flash, read

CI builds it (`build-firmware`, artifact `p4-jpeg-bench-firmware`): `p4-jpeg-bench-rev3.bin`
for chip revision v3.x, `p4-jpeg-bench-rev-lt3.bin` below v3.0. Flash at 0x0 as for
p4-sd-bench. When the run ends it prints a summary of the `RESULT` lines every 5 seconds.

## Measured, 2026-12-19, PNY Elite-X 64 GB, SDR50 with a 16-beat SD burst

On the board (21bb6f3), with the mosaic made from
`2026-12-13-map-attempt-2/captures/campod-se/.../campod-se_00000199_20261213T202028_584624Z.jpg`:

| Quality | Bytes a frame (four planes) | Smaller than RAW10 |
|---|---|---|
| 95 | 6,556,387 | 2.28x |
| 90 | 4,807,859 | 3.11x |
| 85 | 3,902,585 | 3.83x |
| 75 | 2,949,876 | 5.06x |

The hardware encoder took 84 ms for all four planes at every quality. Ten frames at quality
90, split, encoded and written to SD as four files each, averaged 1062 ms a frame (0.94 fps):
split 613 ms, encode 84 ms, write 365 ms. The split, one plane per pass with byte-wise
stride-2 reads from PSRAM, is the bottleneck; it is now one pass per row pair through an
internal-SRAM line buffer.

The row-pair split (dff07b9) took 422 ms a frame, with no sampled pixel wrong. Ten serial
frames averaged 1096 ms (0.91 fps): clean frames 760-850 ms, but one card stall (2674 ms,
then 1791 ms) landed in the run. The run is now pipelined.

Pipelined (c2ee62d), thirty frames at quality 90: **1.50 fps end to end**, through one card
stall (frames 12-13 written in 1044 and 2423 ms; the rest 298-408 ms). Compute (split and
encode) averaged 579 ms a frame, up from about 511 serial as the writer's DMA shares PSRAM;
the encoder waited 2291 ms in all for a free slot. The split broke down per frame as 122 ms
copying rows in from PSRAM, 185 ms de-interleaving in SRAM and 121 ms copying plane rows out.

Replaying those write times against frames that arrive at a fixed rate and are lost if they
wait more than one period (p4-local): at 1 fps, two slots lose one frame of the thirty and
three lose none; at one every 0.8 s, three slots lose one and four none. The mosaic, two plane
buffers and three 5 MB slots come to about 33 MB, over the 32 MB of PSRAM; a third slot needs
one plane buffer instead of two.

### Camera-paced capture (p4-local, local builds of this directory's Dockerfile)

One plane buffer instead of two, so a third frame fits: the split reads each mosaic row
twice, 658 ms a frame at the default -Og (copy in 234, de-interleave 304, copy out 117) and
510 ms at -O2 (de-interleave 153), which `sdkconfig.defaults` now sets. The ring is 14.9 MB.

Four files a frame was the slow part. With the camera every 2.5 s, so that nothing else
runs while a frame is written, it took 762 ms a frame to write; with the camera every 1 s,
881 ms, and over 300 frames the mean climbed from 831 to 970 ms as the directory grew. One
stream, preallocated, with 512-byte-aligned plane records: 339 ms and 319 ms in the same two
phases. Unpadded, the stream and one file a frame were slower than four files (1.2-1.3 s a
frame): a write that starts part-way into a sector costs FatFs a sector read and rewrite,
and hands the SD host the rest from an address that is not cache-line aligned.

The stream, long runs (c630aab):

| Camera every | Frames | Dropped | Overrun | Write a frame, median / p90 / max | Over 1 s | Ring peak |
|---|---|---|---|---|---|---|
| 1000 ms | 300 | 0 | 0 | 253 / 482 / 3098 ms | 23 | 13.8 MB, 4 frames |
| 750 ms | 200 | 0 | 6 | 250 / 286 / 2528 ms | 10 | 13.7 MB, 4 frames |
| 1000 ms, again (6c84a83) | 300 | 0 | 2 | 252 / 364 / 3017 ms | 18 | 13.8 MB, 4 frames |
| 750 ms, again (6c84a83) | 200 | 0 | 85 | 258 / 471 / 3026 ms | 17 | 13.8 MB, 4 frames |

The six overruns at 750 ms are frames 3-8. The first frame of that phase, the first written
after its 1.2 GB preallocation, took 2528 ms to write and frame 2 1417 ms. The phase's encoder waited 387 ms
in all for ring space, at most 222 ms at a time. Compute (split and encode) was 647 ms a frame. The repeat, on the same card, overran two frames at 1 s (frames 61-62) and 85 of 200 at 750 ms:
1 fps holds with a little to spare on this card, 750 ms does not. The ring
peaked at 13.8 MB of 14.9 with frames of 4.8 MB; sensor planes will compress worse than the
still's, and so take more of it.

### A second card (4d7fc7c)

A SanDisk Extreme 256 GB (U3, A2, V30), FAT32, failed every SDR50 tuning read at 100 MHz
(`read_tuning_block` 0x107), then the mount (`ESP_ERR_TIMEOUT`); the PNY tunes at phase 2 on
the same board. The firmware now power-cycles the card and mounts it at high speed (40 MHz,
3.3 V) when SDR50 fails. There, the stream at 1 s: 300 frames, none dropped or overrun, write
median 591 / max 633 ms, never over 1 s, ring peak 2.4 MB. At 750 ms, 196 of 200 frames were
written and 193 overran, with compute (768 ms a frame) longer than the period. Slower per frame
than the PNY at SDR50 but without its stalls. Making the SDR50 tuning work on this card is a
hardening item, not on the bring-up path.

### The stream read back (724986f)

`split_stream.py` on the PNY's `p4run/a.p4s` (1.9 GB, phase a, 300 frames at 1 s): the end
record, 300 frames, 1200 planes; every plane byte-identical across all 300 frames (one
sha256 each), as the same mosaic was encoded each time; frame 0 identical to an earlier
run's `f00_*.jpg`; frame 299's Gb decodes to the aerial image, 2304x1296 L, mean absolute
difference 2.46 from the source plane, at most 24.
