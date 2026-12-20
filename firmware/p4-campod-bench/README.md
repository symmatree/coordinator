# p4-campod-bench -- the campod capture path on the ESP32-P4-DevKit, end to end

Part of the ESP32-P4 campod exploration (coordinator#824). The IMX708 at full resolution, one
frame a second, each frame split into its four Bayer planes at 8 bits, encoded as grayscale
JPEGs by the hardware encoder, and written to the SD card as one preallocated stream. It joins
`../p4-imx708-bench` (the camera) and `../p4-jpeg-bench` (planes, JPEG, ring, stream). The
board's wiring, the register partition and what it took to get frames are in
`../p4-imx708-bench/README.md`. The card's power cycle, the SD DMA burst and the stream format
are in `../p4-sd-bench` and `../p4-jpeg-bench`.

## What it does

1. Power-cycles and mounts the card, at SDR50 or, failing that, at high speed, with the 16-beat
   SD DMA burst.
2. Software-resets the sensor and writes the register partition (`make_regs.py` in
   `../p4-imx708-bench`, flashed at 0x3F0000). It then sets the controls: frame length
   38,037 lines (one second: a line is 15648 pixel clocks at 595.2 MHz, 26.29 us), the Pi
   driver's default exposure and gains, no test pattern. The frame length sets the frame
   rate, not the exposure: exposure is its own register, here 0x640 lines = 42 ms, with
   analog gain 112 (the sensor's minimum) and digital gain 0x100 (1x).
3. Allocates one RAW10 frame buffer (14.9 MB), one plane buffer (3 MB), and a ring of encoded
   planes in the rest (14.9 MB).
4. Captures `RUN_FRAMES` (120) frames. For each frame end, one core splits the four planes
   (each pixel's top 8 bits, the RAW10 group's high bytes) and encodes them at quality 90 into
   the ring. A task on the other core writes them to `p4cap/run.p4s`: the stream format in
   `../p4-jpeg-bench/README.md`, read back by its `split_stream.py`.

One frame buffer is enough because at one frame a second the sensor sends a frame's 2592 lines
in about 68 ms and is then silent. The four planes have to be out of the buffer before the next
frame starts arriving, about 932 ms after this one ended. A frame whose split finishes later is
counted as *overrun*. Frames that end while the previous one is still being handled are
*dropped*.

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
