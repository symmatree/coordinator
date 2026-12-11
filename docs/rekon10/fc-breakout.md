# FC breakout board

[Back to index](README.md) | [Flight platform](flight-platform.md)

A board beside the FC that every FC connection passes through. Short whips of very flexible
wire run from the FC pads to the board, and the pigtails to the rest of the vehicle plug into
board-mounted sockets on it. **Planned as a PCB (2026-11-23); on the vehicle now as two
protoboard daughterboards** ([build log](flight-platform-build-log.md#fc-breakout-daughterboards-and-the-backup-fc-goes-in-2026-11-23)).
The PCB's KiCad project is [fc-breakout/](fc-breakout/README.md).

## What it is for

- **A vibration firewall between the FC and its wiring.** The FC's solder joints flex far
  less in ordinary handling, so they can be left without hot glue or conformal coating, which
  keeps them easy to adjust or repair.
- **Stress lands on board connectors**, not on wire-to-solder joints at the FC.
- **Moving a peripheral is harmless to the FC.** Relocating a radio, say, means replacing a
  pigtail at a socket.

Not a HAT: it does not sit on the FC. It tacks down to the frame floor in the region in front
of the FC, where the two daughterboards are now.

## On the board

- **Rail buses** for the FC rails the pigtails draw on: 4V5, 5V, 9V (VTX, RELAY4-switched)
  and GND ([flight-platform.md, *Power rails*](flight-platform.md#power-rails-measured-2026-07-27-6s-pack-vtx-off-unless-noted)).
  The 9V whip carries the VTX's current.
- **Signals passed through** to sockets: the UARTs, both I2C buses, buzzer, PPS.
- **Two 3.3 V LDOs**, one per I2C bus: from battery 5V for I2C1's sockets and from USB-side
  4V5 for I2C2's. Every I2C socket carries 3.3 V from its bus's side, whether or not the device
  on it uses it.

## I2C split

| bus | pads | devices | power |
|---|---|---|---|
| I2C2 (ArduPilot bus 0) | DA2 / CL2 | internal baro (DPS310, 0x76), GPS compass, SH1106 | 4V5 side: up on USB |
| I2C1 (ArduPilot bus 1) | DA1 / CL1 | PM02D, rangefinder, and anything else on 5V | battery side: dark on USB |

FC-side consequences: `BATT_I2C_BUS` becomes 1 for the PM02D, and the compass detects with a
new device id on I2C2, so it needs a fresh calibration ([ardupilot.md](ardupilot.md),
`ardupilot/inputs/gps-compass.param`).

## Sockets (PCB)

All JST XA, board-mounted; the pigtails plug in.

| socket | pins | notes |
|---|---|---|
| I2C1 x 3: rangefinder, PM02D, spare | GND, 3V3 (5V side), SDA1, SCL1 | the PM02D uses only SDA and SCL; it takes no power from the board and gives none (its BEC is not used) |
| I2C2 x 3: GPS compass, SH1106, spare | GND, 3V3 (4V5 side), SDA2, SCL2 | the GPS compass takes its power from the GPS serial socket and leaves 3V3 unused |
| GPS (UART2), ELRS (UART6), mLRS (UART7) | GND, 4V5, TX, RX | |
| spare 4V5 and spare 5V | GND, 4V5 or 5V, T1, R1 | both on UART1, the only free UART (no UART5; UART8 is ESC telemetry); one is used at a time, the socket choosing the power domain |
| VTX (UART3) | GND, 9V, T3, R3 | the 9V whip carries the VTX's current |
| Coordinator (UART4) | GND, R4, T4, S12, S11 | 5-pin, straight through to the Coordinator HAT's FC link: the Pi's TX lands on R4, PPS (through 1k at the HAT) on S12, the spare GPIO on S11 |
| Buzzer | 5V, BUZ-, GND | |

TX and RX are named from the FC. The I2C and serial sockets are both 4-pin.

## Whips

Each whip drapes off the nearest side of the FC rather than running in one bundle, so the
whips do not weigh each other down and couple the FC back to the frame.

Ground runs as three whips, from the FC's left, bottom and right sides, and 5V and 4V5 as two
each; the board joins each set on one net. The PCB's reasons: every signal group has a ground
return beside it, and a broken whip, the failure the breakout exists to contain, leaves ground
and the rails connected. 9V has one pad on the FC and one whip.
