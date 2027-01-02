# p4-pps-bench -- the IMX708's frame timing against the PPS

The first measurement for locking the pod's frames to the PPS (coordinator#1031): the camera
running free on the ESP32-P4-DevKit, and nothing else.

- **The module crystal's rate** against the PPS: how far the frames drift each second.
- **The stamp's scatter** with nothing else running.
- **Which frame a frame-length write takes effect on.** libcamera lists 3 frames for the IMX708
  (`vblankDelay` in `camera_sensor_properties.cpp`).

## What it does

The sensor runs at a frame length of 38,037 lines, one second, at 1 ms exposure. Frames go to a
PSRAM buffer and are not read. One counter, the MCPWM capture timer, stamps:

- **The PPS** (EXT2 pin 12, GPIO21, falling edge), latched in hardware by the edge.
- **Each frame's end,** latched by software as the first act of the CSI DMA's done interrupt
  (`on_get_new_trans`).
- **`on_trans_finished`** for the same frame. IDF's driver cache-syncs the 14.9 MB buffer between
  the two calls.

From frame 60 the frame length steps up 100 lines (2.6 ms) and back every 20 frames, eight steps
in all: two written straight after a frame ends, two half a second later, then the same again.
After frame 200 it stays at 38,037 until the board is reset.

The sensor is set up from the register partition at 0x3F0000
([p4-imx708-bench](../p4-imx708-bench/README.md), "The register partition"). The PPS wiring is
[p4-link-bench](../p4-link-bench/README.md)'s.

## Build, flash, read

```sh
docker build -t p4-pps-bench . && docker run --rm -v "$PWD/out:/out" p4-pps-bench
esptool --chip esp32p4 -p /dev/ttyACM0 write-flash 0x0 out/p4-pps-bench-rev-lt3.bin
```

The console has one line per event; counts are the capture timer's, 32 bits, wrapping:

| Line | |
|---|---|
| `HZ <hz>`, `LINES <n>` | the timer's rate and the frame length, at boot |
| `P <count>` | a PPS edge |
| `F <frame> <count>` | a frame's end |
| `D <count>` | `on_trans_finished` for the frame just ended |
| `W <frame> <lines> <ms>` | a frame length written that many ms after that frame's end |
| `T <frame> <C>` | the sensor's temperature register, every tenth frame |
| `LOST <n>` | stamps dropped, in total |

`analyze.py console.log` puts every stamp on PPS time, so the P4's own clock drops out, and
prints the drift, the scatter and each step's effect.

## Measured (2026-12-25)

Main at 74c5cfd, chip v1.3, one Camera Module 3, on the coordinator's bench with its HAT's PPS;
1499 pulses and 1498 frames, none missing.

- **A frame-length write takes effect on the third frame.** With W the frame that ended before
  the write, the periods ending at W+1 and W+2 were unchanged and the one ending at W+3 moved by
  100.00 lines. All eight steps did the same, written straight after the frame's end or half a
  second later.
- **Drift against the pulse:** 5.4 us a frame over the first 10 frames, 6.2 at four minutes, and
  6.57 from about 17 minutes on, a quarter of a line. The sensor's temperature register went from
  24 to 28 C.
- **The frame-end stamp's scatter:** sd 0.03-0.19 us about each minute's own straight line, worst
  0.44 us.
- **`on_trans_finished`** came 14.8 us after the interrupt's first act (sd 0.2, max 22.4).
- **The P4's own clock** ran 4.74 ppm fast against the PPS; the pulse interval's sd was 0.05 us.
