# p4-imx708-bench -- full-resolution IMX708 RAW10 on the ESP32-P4-DevKit

Part of the ESP32-P4 campod exploration (coordinator#824): can the Olimex ESP32-P4-DevKit read
the Raspberry Pi Camera Module 3's IMX708 at full resolution, 4608x2592 RAW10, through its
MIPI CSI receiver, with the ISP out of the way?

## What it does

1. Reads the chip ID over the camera I2C bus (0x0016 at 0x1A, expected 0x0708).
2. Software-resets the sensor and writes the register sequence from the `regs` partition
   (below), then the controls the Pi driver sets after it: frame length 2650 lines, exposure
   0x640, analog gain 112, digital gain 0x100, no flips.
3. Streams 4608x2592 RAW10 over two lanes at 900 Mbps into two PSRAM frame buffers in turn,
   freezes one, and checks it:
   - **solid colour** (test pattern 1, R/Gr/B/Gb = 0x155/0x2AA/0x0F0/0x30F): every 5-byte
     RAW10 group of a row should be the same, R,Gr on even rows and Gb,B on odd for RGGB;
   - **PN9** (test pattern 4): prints a sample of three rows.

Each step prints a `RESULT` line, and the summary repeats every 5 s after the run.

## The register partition

The register values are not in this repository. `make_regs.py` fetches Raspberry Pi's
`drivers/media/i2c/imx708.c` at a pinned commit, refuses it unless its sha256 and the entry
count of each table it uses match what the script was written against, and writes the
full-resolution start-up sequence of `imx708_start_streaming` as a partition image:

```sh
python3 make_regs.py regs.bin            # or: make_regs.py --driver imx708.c regs.bin
esptool --chip esp32p4 -p COM4 write-flash 0x3F0000 regs.bin
```

The sequence: `mode_common_regs`; the PDAF gains, only if 0x7b10 reads 0x40 (the driver writes
them once per power-on); `mode_4608x2592_regs`; `link_450Mhz_regs`; the quad-Bayer correction
(0xC429 = 2, 0xC428 = 0). The image's layout is in `make_regs.py`'s docstring: a header with a
magic, version, record count, CRC-32 and the source, then 8-byte records. The firmware refuses
an image whose magic, version or CRC does not match.

The board's wiring, from the Rev F schematic and Olimex's `camera_spi_lcd` example: the camera
I2C is GPIO7 (SDA) and GPIO8 (SCL), shared with the DSI connector, EXT1 and UEXT. The
connector's IO0 (the module's power enable) and IO1 are pulled up and not wired to a GPIO, so
the module is powered whenever the board is and the firmware cannot reset or power-cycle it.
The MIPI PHY runs from LDO VO3 at 2.5 V. The I2C scan also finds 0x0c (taken to be the
module's DW9807 focus driver), 0x50 and 0x64.

## Build, flash, read

```sh
docker build -t p4-imx708-bench .
docker run --rm -v "$PWD/out:/out" p4-imx708-bench   # p4-imx708-bench-rev3.bin, -rev-lt3.bin
esptool --chip esp32p4 -p COM4 write-flash 0x0 out/p4-imx708-bench-rev-lt3.bin
```

The regs partition at 0x3F0000 survives app flashes, as p4-jpeg-bench's mosaic at 0x400000
does.

## Found on the way (2026-12-19, chip v1.3, ESP-IDF v6.1.1)

- **The ISP has to exist even when it is bypassed.** CSI data reaches the bridge and its DMA
  through the ISP's input stage, which runs in bypass too. With no ISP processor the sensor
  streamed and both data lanes were in high-speed mode, but the CSI host logged no packets and
  no errors and no frame arrived. With `esp_isp_new_processor` (`ISP_INPUT_DATA_SOURCE_CSI`,
  RAW10 in and out, `bypass_isp`) frames arrive. `esp_isp_enable` refuses a bypassed processor;
  it is not needed.
- **In bypass, the ISP's line size counts 32-bit words, and IDF caps the width anyway.**
  `esp_isp_new_processor` refuses `h_res` over 1920 (`ISP_LL_HSIZE_MAX`) even with
  `bypass_isp`, though in bypass it writes `ceil(h_res * bits / 32)` to `frame_cfg.hadr_num`.
  So the processor is made at 1920 and `ISP.frame_cfg.hadr_num` is set to 4608 * 10 / 32 - 1
  = 1439 after. The CSI bridge's own `hadr_num`, which IDF fills with 4608 in a 12-bit field
  (512), did not matter.
- **The sensor needs a software reset at every start.** With power and reset not wired, a
  board reset leaves the sensor as the last run left it; rewriting the tables over that, or
  streaming again after a stop, left its frame counter (0x0005) stuck and the lanes in stop
  state. Writing 0x0103 = 1 first fixes both.
- **`esp_cam_ctlr_alloc_buffer` is not cache-line aligned**, and the CSI driver's own
  `esp_cache_msync` of the buffer then fails at start. The frame buffers are
  `heap_caps_aligned_calloc(128, ...)`.
- **`MINIMAL_BUILD` leaves PSRAM out unless a component requires `esp_psram`**: with only
  `CONFIG_SPIRAM=y` the heap had no PSRAM.
- The CSI data-type filter is set to RAW10 only (0x2b); the default range, 0x12-0x2f, would
  also pass the sensor's embedded-data lines into the frame buffer.

## Measured

At 2d90363, solid colour: all 2592 rows uniform, no 5-byte group of the frame differing, even
rows `55 aa 55 aa 99` (R 0x155, Gr 0x2AA) and odd rows `c3 3c c3 3c 33` (Gb 0x30F, B 0x0F0):
the packing and the Bayer order (RGGB) are right. The frame filled the buffer to its last byte
(14,929,920) and the 4 KB after it was untouched. PN9 frames came out identical from run to
run, which shows the path is stable, not that the PN9 is decoded right; the solid colour is
the check on the packing.

14.35 fps is the sensor free-running at frame length 2650, not the design rate: the campod
takes one frame a second, set by a longer frame length or by locking frame start to the PPS
(coordinator#824).

## Open (2026-12-19)

- **Getting a real frame off the board.** The last step captures with the test pattern off,
  at the driver's default exposure (0x640 lines, 42 ms) and gains, and sends the whole frame
  over the console as base64 between `P4FRAME BEGIN` and `P4FRAME END`. `get_frame.py` takes it
  out of a capture of the console and checks the length and CRC-32. Through the USB Serial/JTAG
  driver, with a 32 KB transmit ring, the 14.9 MB frame took 39 s. Along the way: the dump's
  line buffer was a third of its size, which reset the board mid-dump (fixed); and the default
  console busy-waits on the port at about 11 KB/s, which starved the idle task into the task
  watchdog.
  The first strips (2026-12-19, 23:40, dark room) were at the black level (64 +/- 2); at 2602
  lines and gain 960 they spread to 54-90, so exposure and gain act. The first full frame
  (2026-12-20, daylight, the camera lying by a keyboard, CRC d81c6584) shows the keycaps and
  their legends. It is overexposed: medians R 366, Gr 843, Gb 842, B 481; 42% of green and
  11% of blue pixels at 1023. It is also out of focus: the module's focus motor (0x0c) is not
  driven, so the lens is at rest.
  At the campods' settings (`containers/campod-camera`: shutter pinned at 1 ms, gain left to
  auto-exposure), the firmware takes three frames at 38 lines (1 ms), each setting the next
  one's analog gain to bring the green median (black level 64) to 256, then the still. The same
  scene came out at a green median of 255, nothing clipped (CRC a6f9427a). Focus is still
  untouched: the flight modules (Arducam B0310) have a fixed lens and no focus motor.
- **A wedged link, cleared only by a power cycle (observation).** After a string of board
  resets while the sensor streamed, a run's software reset and full setup left the sensor
  streaming, but the CSI host flagged errors and no frame completed:

  ```
    sensor: mode_select=1 frame_count 4 -> 11 in 500 ms
    host: phy_rx=0x00030000 stopstate=0x00000000 main=0x0000003e phy_fatal=0x00000000 pkt_fatal=0x00000002
    host: phy=0x00000000 bndry=0x00000001 seq=0x00000001 crc=0x00000001 pld_crc=0x00000001 data_id=0x00000000
    bridge: int_raw=0x00000025 frame_cfg=0x01200a20 data_type_cfg=0x00002b2b csi_en=0x00000001
  RESULT test="solid colour stream" frames=0 fps=0.00 frozen=0
  ```

  Board resets (esptool's) did not clear it; unplugging the board's USB did, and the next run's
  solid-colour check was exact again. On this board the module's enable is pulled up with no
  GPIO, so the firmware has no way to power-cycle the sensor; which side held the bad state,
  sensor or P4, was not established.
- **PN9 is not decoded.** The rows printed are stable from run to run; checking them needs
  the sensor's PN9 definition (bit order, and how it maps onto 10-bit pixels).
