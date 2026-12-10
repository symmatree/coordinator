# Coordinator HAT

[Back to index](README.md)

A board that sits on the Coordinator's 40-pin header and replaces the hub board's
[PPS distribution](central-hub.md#pps) and its pigtails. It carries the DS3234 directly
rather than the SparkFun breakout, and brings everything the Coordinator's header feeds out
to board-mounted connectors. **Design in progress (2026-11-22); not built.** The KiCad project
is [coordinator-hat/](coordinator-hat/README.md).

The signal reasoning that carries over unchanged -- which edge is the second, why the
timestamped edge is driven by the output buffer, the per-leg 1k, what the LED's three states
mean -- is in [central-hub.md, *PPS*](central-hub.md#pps) and is not repeated here.

## Mechanical

- **Attaches to the Pi's own male 40-pin header** one of two ways: through a female header
  soldered to the board, for development, or with the board's through-holes slid onto the Pi's
  pins and soldered partway up them, which sits it lower than the standard HAT spacing while
  keeping an air gap above the Pi. The campods get a simpler board soldered straight onto their headers
  ([campod.md, *Header board*](../campod.md#header-board)).
- Holes line up with the Pi's four M2.5 mounting holes (58 x 49 mm centres), so the HAT
  stands off on the same posts. The HAT outline is the first choice; overhanging it is the
  fallback if the parts do not fit.
- **Parts on both sides.** Some go on the underside, where they have to clear the Pi's own
  parts at whatever height the board ends up. The Coordinator runs with no cooling and no
  thermal problems; the board should not make that worse, so underside parts stay clear of the
  SoC and the air gap stays open.
- **The SH1106 display is off the board**, on a 4-pin JST XA cable, so it can go wherever it
  can be seen. The rest of the Coordinator stack goes below the Coordinator: the dehoused USB
  hubs ([central-hub.md, *USB 2.0 hub*](central-hub.md#usb-20-hub)).
- **The HAT carries one hub mechanically**, as a daughter board on that hub's own screw
  holes. No electrical connection between the two.

## PPS consumers

| consumer | count | status |
|---|---|---|
| campods | 4 | flying hardware |
| Coordinator (GPIO24, header 18) | 1 | flying hardware |
| LED | 1 | flying hardware |
| blackfly pod (chrony) | 1 | flying hardware |
| blackfly trigger line ([flir-blackfly-s.md, *Trigger*](flir-blackfly-s.md#trigger)) | 1 | flying hardware |
| FC (`S12`, [flight-platform.md](flight-platform.md)) | 1 | flying hardware |
| four more cameras around the waist | 4 | future |
| OAK-D or another camera taking a pulse | 1 | future |
| **total** | **14** | 9 now |

## PPS distribution

```
DS3234 SQW --> 74LVC1G17 (Schmitt) --+--> 74AHC541 #1  (8 outputs)
                                     +--> 74AHC541 #2  (8 outputs)
                                     +--> 74AHC541 #3  (8 outputs)
```

24 outputs against 14 consumers, so headers can be spread around the board without every one
being used.

**Why one Schmitt gate instead of a first tier of buffers.** The two tiers on the hub board
exist only for the AHC input transition-rate limit, 100 ns/V at VCC = 3.3 V, which SQW's
open-drain RC edge cannot meet into many tied inputs. A Schmitt-trigger input has no
transition-rate limit, so SQW drives one input and its pull-up is no longer set by edge rate.
The 1G17's push-pull output drives the tied inputs of all three '541s: 24 inputs at up to
10 pF each is about 240 pF, which a push-pull output charges in nanoseconds against the
~330 ns rise the 100 ns/V limit allows.

| part | package | pitch | role |
|---|---|---|---|
| `DS3234S#` | 20-pin 300-mil SO | 1.27 mm | RTC with integrated TCXO; SPI0, CE0 |
| `SN74LVC1G17DBVR` | SOT-23-5 | 0.95 mm | Schmitt-trigger buffer on SQW |
| `SN74AHC541DW` x 3 | SOIC-20 wide | 1.27 mm | octal buffer, flow-through pinout (inputs one side, outputs the other); inputs tied, OEs grounded |

Per package: 0.1 uF from VCC to GND at the pins. The DS3234 also needs its backup-cell
holder on the board, since that comes off the breakout: a 12 mm coin-cell holder, for the same
cells the breakout takes, on an edge so the cell can be changed with the board soldered down. The per-leg 1k stays on every output
leg except the Coordinator's.

## Pi header, carried through

Taken from the current wiring ([central-hub.md](central-hub.md#coordinator-spi-block---rtc-breakout)):

| header pins | function | on the HAT |
|---|---|---|
| 17-24 | 3V3, PPS in (GPIO24, 18), SPI0 MOSI/MISO/SCLK, CE0 (24), GND | DS3234 on SPI0 CE0; a buffer output to header 18 |
| 1, 3, 5, 7, 9 | 3V3, SDA1, SCL1, GPIO4, GND | SH1106 front-panel display, on a 4-pin JST XA |
| 6, 8, 10 | GND, TXD (GPIO14), RXD (GPIO15) | FC link, a 5-pin JST XA (*Connectors*) |
| 35, 38, 40, 12, 11 | SPI1 MISO, MOSI, SCLK, CE0, CE1 (`spi1-2cs` overlay) | two accelerometer connectors, one per chip select; SPI0 is left to the DS3234 |
| 2, 4 | 5V | the Coordinator's power, from the board's 5 V bus (*Power*, below) |
| 16 | GPIO23 | spare signal to the FC connector, through 1k, 100k pull-down |

## Power

The payload's 5 V distribution, today the UBEC's Wago bus ([central-hub.md, *5V supply and
distribution*](central-hub.md#5v-supply-and-distribution)), moves onto the board.

- **Input:** the existing XT30 from the Castle UBEC, soldered through-hole to the board's power
  section, with a TVS diode (6 V standoff, above the BEC's 5.25 V default) and a bulk capacitor at the input for transients. The
  bus copper is sized for the UBEC's 9 A continuous.
- **Fuse:** one for the whole bus, 10-12 A, soldered to the board with no clip or holder, so
  vibration cannot unseat it.
- **Soft start:** after the fuse, a P-FET whose gate-drain capacitor sets the turn-on slew, so
  the bus comes up over about a millisecond whatever it is plugged into (values in
  [coordinator-hat/README.md](coordinator-hat/README.md)). Power is handled safely at
  the board's own boundary, since the same board is planned for the rover, whose power setup may
  differ; on the bench here it is a barrel jack into a mains adapter that is already live. It
  carries the whole bus current.
- **Outputs:** every off-board PPS leg is a 3-circuit Molex Micro-Fit 3.0 carrying 5 V, GND and
  PPS, so each also has power available: 12, one per PPS consumer in the table above other than
  the LED and the Coordinator's own input. The FC's PPS leg rides the FC link instead, so one of
  the 12 is spare. A 43650
  header on the board; a 43645 housing and 43030 crimp terminals on the cable. Molex rates the
  43030 terminal at 8.5 A per contact and the 43650 header at 5 A or 8 A depending on the agency
  ([datasheet 987650-5984](https://www.molex.com/content/dam/molex/molex-dot-com/en_us/pdf/datasheets/987650-5984.pdf)).
  At a campod, the header board takes 5 V to pins 2 and 4, GND to a ground pin and PPS to pin 37
  (GPIO26). The USB data for the gadget network runs separately, on the Adafruit DIY USB ribbon
  parts.
- **Coordinator:** powered the same way, on its header's 5 V pins from the bus, not through its
  USB-C input, through an ideal diode so a supply plugged into its USB-C cannot drive current
  back into the bus. Each campod has its own at the Zero end, on its header board.
- **Power monitor:** voltage and current on the input feed, an INA219 on I2C1 read by the
  Coordinator.
- **Other loads:** three 2-pin Micro-Fit 3.0 outputs (5 V, GND) for whatever else needs power,
  so no load is a solder joint on the board.

## Connectors

- Board-mounted connectors throughout, in place of pigtails.
- PPS legs ride the Micro-Fit outputs (*Power*). The no-retention JST stays inline in the
  cable as a breakaway.
- Where the connectors sit on the board is Seth's layout.
- FC link: a 5-pin JST XA carrying TX, RX, the FC's PPS leg, ground and a spare GPIO for an
  out-of-band signal in either direction (unconnected at the FC for now; pad S11 is a candidate).
  The display's XA is 4-pin, so the two cannot be swapped. The breakaway JST stays inline in the
  middle of the wire, where a tug is more likely to separate it cleanly.
- The campod accelerometer pigtail is an 8-pin JST GH ([campod.md](../campod.md), *Electrical*).

## Open

- Whether the power section fits on this board or goes on a second one: edge space for the
  connectors decides it.
- Which other loads come off the bus -- the OAK-D, the second hub that powers the blackfly.
