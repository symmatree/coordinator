# Coordinator HAT -- KiCad project

KiCad 10 project for the board in [../coordinator-hat.md](../coordinator-hat.md), which holds
the design and the decisions; this directory holds the files. Open `coordinator-hat.kicad_pro`.

## What is in the files

- **Schematic:** every part with its footprint, connected by net labels on each pin, laid out
  in a grid rather than drawn. ERC is clean.
- **Board:** the 65 x 56.5 mm HAT outline, the four M2.5 mounting holes at 3.5 mm from each
  edge, and the 40-pin header in place. Every other footprint carries its nets and is parked to
  the right of the outline for placement. Nothing is routed.
- **`hat.kicad_sym`:** the DS3234, which KiCad's library does not have, drawn from the
  datasheet's pin description (pins 2 and 7-14 are N.C. and tied to ground, as it requires).

## Placement of the header

The header footprint is a 2x20 socket on the **bottom** layer, since the socket body sits under
the board; from above its pads match the Pi's own header. Pin 1 is at (8.37, 4.77) mm: the
header is centred between the two top mounting holes with its rows straddling the hole line,
pin 1 on the inner row at the left, pins 2/4 (5 V) on the row along the board edge. Check that
against Raspberry Pi's mechanical drawing before ordering. Soldered straight onto the Pi's pins
instead of a socket uses the same pads.

## Parts that are a starting choice

Picked from KiCad's own libraries where a symbol and footprint exist; each is a place to change
the part, not a settled choice.

| ref | part | role |
|---|---|---|
| F1 | Littelfuse NANO2 453, 10 A | the one bus fuse, soldered |
| D1 | SMBJ5.0CA | input TVS |
| R1, U1 | 2 mOhm 2512, INA228 at 0x40 on I2C1 | input power monitor, sharing the bus with the display |
| Q1, R2, R3, C3, C4 | Si7141DP P-FET, 1M / 10k, 47 nF, 470 uF | soft start: the gate-drain capacitor sets the turn-on slew (about 1 ms with these values) into the bulk capacitor |
| U2, Q2, C5 | LM74700 (SOT-23-6) with CSD17578Q5A, 0.1 uF VCAP | ideal diode on the Coordinator's 5 V; FET source on the bus, drain to the Pi, per the LM74700 datasheet |
| U3-U7 | DS3234, 74LVC1G17, 3 x 74AHC541 | PPS: the Coordinator's leg and the LED from U5, legs 1-12 spread across U5-U7, the rest of U7 spare |
| J6-J17 | Molex Micro-Fit 3.0, 43650 vertical, 3-pin | the 12 legs: pin 1 5 V, pin 2 GND, pin 3 PPS through 1k |
| J18, J19 | JST GH 8-pin | accelerometers on SPI1 CE0 / CE1, in the campod pigtail's order (VCC, CS, INT1, MOSI, GND, MISO, GND, SCL; INT1 not connected) |
| J20 | JST GH 4-pin | SH1106: GND, 3V3, SDA, SCL |
| J21 | JST GH 4-pin | FC serial: GND, TX, RX |
| J1 | 1.5 mm² wire pads | the XT30 pigtail |
| J2-J4 | 0.5 mm² wire pads | 5 V pigtails |

## Before routing

- **Clearance rule.** The INA228's 0.5 mm pitch footprint has 0.15 mm between pads, under
  KiCad's default 0.2 mm, so DRC flags it until the board's rules are set for the fab.
- **Power nets** (`VIN_*`, `+5V`, `PI_5V`, `GND`) carry up to the fuse's 10-12 A and want
  wide tracks or pours; a net class for them is not set yet.
- **The GH pigtail order** is from the campod docs, as seen from the back of the plug; check
  it against a made-up pigtail before committing the connector orientation.
