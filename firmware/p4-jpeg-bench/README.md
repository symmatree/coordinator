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
   as GRAY; per-plane bytes, split time and encode time.
3. **Thirty frames at quality 90, pipelined**: one core splits and encodes a frame into one of
   two slots while a writer task on the other core writes the previous one to the SD card through
   FAT at UHS-I SDR50 with a 16-beat SD burst: frames per second end to end, compute and
   write times per frame, and how long the encoder waited for a free slot.

Frame 0's four planes are left on the card as `f00_R.jpg` ... `f00_B.jpg`; the rest are
deleted. The card is power-cycled at boot as in `../p4-sd-bench` (VO4 to 3.3 V, then 1 s off
with the lines driven low).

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
