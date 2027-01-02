# p4-link-bench -- CAN and PPS on the ESP32-P4-DevKit

The pod end of the umbilical in coordinator#1020: the Olimex ESP32-P4-DevKit's TWAI controller
on a CAN bus through an Adafruit CAN Pal, and the Coordinator HAT's PPS timed by the P4.
[feather-slcan](feather-slcan/README.md) is the coordinator end of the bus.

## Wiring

| P4 pin | to |
|---|---|
| EXT2 pin 11 (GPIO22) | CAN Pal TX |
| EXT2 pin 10 (GPIO23) | CAN Pal RX |
| EXT1 pin 1 (3.3 V), pin 2 (GND) | CAN Pal VCC, GND |
| EXT2 pin 12 (GPIO21) | HAT PPS leg pin 3 (3.3 V; the falling edge is the second) |

The CAN Pal's SLNT goes to GND.

## What it does

CAN is classic, at `BITRATE` in `main/link_bench.c` (1 Mbit/s); the other end has to match.

- **Heartbeat:** ID 0x110 every second, a uint32 count and a uint32 uptime in ms, little-endian.
- **Echo:** a frame with ID 0x200 comes back as ID 0x201 with the same data.
- **PPS:** each falling edge is timestamped in microseconds. An interval more than 2 ms from one
  second is printed as suspect and kept out of the statistics.

The console prints every received frame, CAN error and state change, and a status line every
10 s with the CAN state and error counters and the PPS interval statistics.

## Build and flash

```sh
docker build -t p4-link-bench . && docker run --rm -v "$PWD/out:/out" p4-link-bench
esptool --chip esp32p4 -p /dev/ttyACM0 write-flash 0x0 out/p4-link-bench-rev-lt3.bin
```

`rev-lt3` is for chips below v3.0, which is what the pods have.

## Results

The CAN runs, at 250 kbit/s and 1 Mbit/s, are in
[feather-slcan/README.md](feather-slcan/README.md).

**PPS, 2026-12-25,** on the vehicle-style cable, stamped in a GPIO interrupt with nothing else
running: over 211 intervals, 4.9 us longer than one second on the P4's clock, sd 0.3 us, worst
5 us. Intervals counted as suspect were from while the cable was being wired.
