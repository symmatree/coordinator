# Flight platform (as-built reference)

[Back to index](README.md) | [Build log](flight-platform-build-log.md) | [ArduPilot configuration](ardupilot.md)

This doc covers Flight stack, power path into the ESC, FPV link hardware, and radio receiver on the airframe. Excludes VIO / coordinator (see [central-hub.md](central-hub.md), [oak-d-mount.md](oak-d-mount.md))

## Frame

**Rekon FPV Rekon10 Pro Long Range Frame Kit - 10"** (fore-and-aft arm struts; not the V2 kit). [GetFPV product page](https://www.getfpv.com/rekon-fpv-rekon10-pro-long-range-frame-kit-10.html). Local graphic: [attachments/Rekon_FPV_Rekon10_Pro_Long_Range_Frame_Kit_-_10_graphic_info.webp](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/Rekon_FPV_Rekon10_Pro_Long_Range_Frame_Kit_-_10_graphic_info.webp).

Wheelbase **455 mm**, 30.5 mm FC pattern, 19 mm motor pattern. TPU in the kit fits Walksnail and rear GPS / dual FPV antenna layout well.

## FC / ESC mechanical stackup

* **ESC orientation:** TBS Lucid Gorilla **long axis side-to-side** (option 1a). Mid plate drilled for **four Gorilla-pattern** through holes (2.2 mm carbide, drill press); adapters mounted **side-to-side** on the ESC.
* **ESC to frame (final spacer tier):** **Two M2 washers + one M2 nut** between ESC and carbon **mid plate** (clears top plate without shims; room for motor wires soldered to **underside** ESC pads). Earlier **two M2 nuts + two M2 washers** tier was too tall (see build log).
* **Load path (conceptually top to bottom):** M2 **countersunk** screws through upper 30.5 mm Gorilla adapter (unthreaded M2 holes), ESC board, **spacer tier (2x M2 washer + 1x M2 nut)**, **mid plate (carbon)**, then **washer + nut** on the threads below the plate. First dry-fit used **M2x14** countersunk screws with a taller spacer tier; the **final** stack uses the **reduced** ESC spacer tier above so the top plate clears.
* **FC:** **M3x12** through isolation bobbins into **threaded** 30.5 mm adapters, with **two M3 washers** under each bobbin.
* **Bulk cap:** **Rubycon YXJ** 50 V **1000 µF**, 16 x 25 mm, across ESC input with short leads and 28 AWG pigtails into battery pad joint.
* **Dielectric:** **Kapton** on ESC motor pad regions (top and bottom), on mid plate under ESC footprint, on top plate underside over FC connector zone

## Flight controller

**TBS Lucid H7 Flight Controller - ICM42688** -- [TBS product page](https://www.team-blacksheep.com/products/prod:lucid_h7?srsltid=AfmBOoqm1P3rKUduaVLpS7PoSnZ1OvNZD1bLFvPFrDRYj9yclz82P66P), [ArduPilot hardware doc](https://ardupilot.org/copter/docs/common-tbs-lucidh7.html). Manual: [attachments/tbs-lucid-manual.pdf](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/tbs-lucid-manual.pdf). Gorilla pattern PDF: [attachments/tbs-gorilla-mounting-pattern.pdf](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/tbs-gorilla-mounting-pattern.pdf).

**The flight FC, the former backup, is fitted from 2026-11-23**, wired through breakout daughterboards beside it
([fc-breakout.md](fc-breakout.md)): short whips from the FC pads to the boards, and the pigtails below
leave from there. The firmware line and the measurements in this section are from the first unit.

**Firmware flashed (first unit):** Copter 4.7.2 (`fb773567`), `https://firmware.ardupilot.org/Copter/stable-4.7.2/TBS_LUCID_H7/arducopter_with_bl.hex`. Loaded 2026-10-24 as the fix for the FC reporting a flash error at every startup; [`ardupilot/ardupilot-4.7.2-sys/`](https://github.com/symmatree/coordinator/tree/852c8d8/ardupilot/ardupilot-4.7.2-sys) is the `@SYS` export taken right after. Reflashed with the same image on 2026-10-27 after the reboot loop ([build log](flight-platform-build-log.md#fc-reboot-loop-on-every-power-up-cleared-by-a-reflash-2026-10-27)). History: 4.6.3 to 4.7.0 on 2026-07-27, 4.7.0 to 4.7.2 on 2026-10-24.

Default UART to SERIAL mapping is in the Lucid manual (ArduPilot column). **This aircraft's wiring** is summarized in the serial table below and in [ardupilot.md](ardupilot.md).

**VTX power:** Lucid **RELAY4** on **GPIO 83** controls the **9/12 V BEC** rail for HD VTX. Full ArduPilot relay / RC options: [ardupilot.md](ardupilot.md).

**Servo pads S5-S12 are free, and TBS numbers them differently from ArduPilot.** The
silkscreen says `S` for servo where ArduPilot's board page says `M` for motor, so "M11/M12"
appears nowhere in the Lucid manual and a search for it reads as "those pads do not exist".
All eight are exposed with nothing soldered to them; this is a quad using `S1`-`S4`.

| pad | STM32 | ArduPilot | I/O | | pad | STM32 | ArduPilot | I/O |
|---|---|---|---|---|---|---|---|---|
| S5 | PA2 | GPIO(54) | FT | | S9 | PD14 | GPIO(58) | FT |
| S6 | PA3 | GPIO(55) | FT | | S10 | PD15 | GPIO(59) | FT |
| S7 | PD12 | GPIO(56) | FT | | S11 | PE5 | GPIO(60) | FT |
| S8 | PD13 | GPIO(57) | FT | | S12 | PE6 | GPIO(61) | FT |

`S11`/`S12` are the TIM15 `NODMA` pair, which matters for PWM output and not for a GPIO
input, so of the eight they are the least likely to be wanted for something else later.

**`S12` is in use:** the PPS leg from the hub board's buffer tree, as a camera feedback
input -- [time-base.md](../time-base.md) for what it is for, [ardupilot.md](ardupilot.md)
for the parameters. The leg's 1k series resistor is on the hub board, not at this end; the FC end of
the cable is bare wire to the pad. Against it, the FC's clock counts about 999,696 us per RTC second
(~304 ppm, on the FC side; 2026-11-07, 422 contiguous pulses); whether that is the FC's
oscillator is not established.

`FT` is 5 V tolerant, read per pin from the STM32H743xI pin table rather than generalised:
`PA2`/`PA3` are ADC-capable, and analog-capable H7 pins are often `TTa` (3.6 V) instead, so
"all eight" was not safe to assume. Moot for a 3.3 V buffer; it matters if a signal
generator or a 5 V-powered source ever reaches a pad.

**Interrupt capacity for them.** `_attach_interruptI` refuses a pad whose EXTI line event
is already claimed, and on STM32 those are shared by pin *number* across every port. For
pin 6 the users here are `PA6` (SPI1_MISO), `PB6` (I2C1_SCL), `PC6` (USART6_TX) and `PD6`
(USART2_RX); for pin 5, `PA5` (SPI1_SCK), `PB5` (SPI3_MOSI), `PC5` (RSSI_ADC) and `PD5`
(USART2_TX) -- all peripherals, none on EXTI -- and `hwdef` declares no interrupt pins, so
`PE6` (and `PE5`) gets a real hardware-timestamped interrupt. Visible on first use: ISR timestamps are
microsecond-grained where the polling fallback lands on 1 ms boundaries.

FC Connections (first unit; on the spare these leave from the breakout daughterboards):

* RADIO pigtail
  * green - T6
  * yellow - R6
  * red - 4V5 (moved from 5V; lets the RX power/link on USB)
  * black - G
* COORD pigtail
  * green - T4
  * yellow - R4
  * red - N/C
  * black - G
* VTX pigtail
  * red - 9V
  * grey - R3
  * white - T3
  * black - G
* GPS pigtail (4 pin)
  * green - T2
  * yellow - R2
  * red - 4V5
  * black - G
* GPS pigtail (3 pin)
  * red - DA1
  * yellow - CL1
  * black - N/C
* BEEP pigtail
  * red - 5V
  * yellow - Buz-
  * black - G
* RANGE pigtail
  * green - DA2
  * yellow - CL2
  * red - 5V
  * black - G
* SH1106 - 4-pin female Dupont; **inline AMS1117 LDO (5V -> 3.3V) on the VCC line**
  * green - DA1 (I2C1 SDA, shared with GPS compass)
  * yellow - CL1 (I2C1 SCL)
  * orange - 3.3V (from the inline LDO, fed from FC 5V)
  * brown - G
  * Enabled in ArduPilot as `NTF_DISPLAY_TYPE = 2` (sh1106)
* 470 µF 50V capacitor
  * positive - Vbat
  * negative - G
* ESC - TBS-provided cable

### Power rails (measured 2026-07-27; 6S pack, VTX off unless noted)

| Rail | Measured | Feeds / notes |
|------|----------|---------------|
| Vbat | 23.74 V | pack (470 uF cap) |
| 5V | 5.1 V | buzzer, RANGE pigtail, SH1106 LDO input |
| 4V5 | 4.76 V | GPS, RADIO (RX) |
| 3V3 | 3.268 V | logic breakout -- do not use for external device power |
| 9V (VTX) | ~9 V on / 0.4 V off | RELAY4-switched |
| PC1 (current sense) | 9.92 V, fixed | first FC with first ESC; both since replaced |

**Battery monitor: Holybro PM02D (`BATT_MONITOR=21`).**
[Product page](https://holybro.com/collections/power-modules-pdbs/products/pm02d-power-module),
[PX4 page](https://docs.px4.io/main/en/power_module/holybro_pm02d). A digital power module
inline on the pack lead between a pair of XT60s, read over I2C: a TI INA228 in the current HV
version (2S-12S). ArduPilot's INA2XX driver (type 21) handles the INA226, INA228 and INA238 and
probes I2C addresses 0x41, 0x44 and 0x45. FC connector is a 6-pin Molex CLIK-Mate, 2.00 mm
pitch; 5.2 V / 3 A regulated output. The supplied XT60s and 14 AWG leads are rated 30 A
continuous, 60 A for under a minute (retailer listing). It is the source for pack voltage,
current and consumed mAh, and so for the battery failsafes (`BATT_LOW_VOLT=18.6`,
`BATT_CRT_VOLT=18`, `BATT_CAPACITY=8000`).

**The FC's own analog inputs are a second battery monitor** (`BATT2_MONITOR=4`, VBAT on PC0
and the ESC's current shunt on PC1), logged as `BAT` instance 1 beside the PM02D so the two
read the same flight. It drives no failsafe and has no voltage threshold, so it cannot
block arming.

**ESC serial telemetry** (SERIAL8) still reports per-motor voltage, current, RPM and
temperature, from **stock AM32 v2.22** ([ESC / Firmware](#firmware)), so its voltage and
current are on AM32's generic constants for this target.

## Serial ports (as wired)

| UART | SERIAL | Device | Protocol (ArduPilot) | Baud | Notes |
|------|--------|--------|----------------------|------|-------|
| USB | SERIAL0 | -- | MAVLink2 (2) | 115200 | USB console (bench Mission Planner) |
| 2 | SERIAL2 | Holybro F9P Rover Lite | GPS (5) | 115200 | also I2C compass |
| 3 | SERIAL3 | Walksnail VTX | MSP DisplayPort (42) | 115200 | JST to **TX3/RX3** for data only; VTX power on other FC pads |
| 4 | SERIAL4 | Coordinator (Pi 4B, VIO) | MAVLink2 (2) | 1500000 | Companion VIO link; cabled and active at 1.5 Mbaud (as-flown 2026-07-09) |
| 6 | SERIAL6 | Matek ELRS R24-TD | MAVLink2 (2) | 460800 | Boxer MAVLink; [ground-station.md](ground-station.md) |
| 7 | SERIAL7 | RadioMaster RP4TD (mLRS) | MAVLink2 (2) | 57600 | Corrections up, telemetry down, to the attic Ranger; pads R7/T7 |
| 8 | SERIAL8 | ESC | ESC telemetry (16) | auto | FC ribbon |
| OTG2 | SERIAL9 | -- | 115200 | -- |

**FC parameters:** the full Mission Planner export and the subsystem-decomposed fragments now live in coordinator [`ardupilot/`](../../ardupilot/README.md) (ground-truth `rekon10-methodi.param` + `inputs/*.param` with per-param rationale/provenance). Rationale and wiring context: [ardupilot.md](ardupilot.md).

### ELRS model match

**R24-TD** + **Boxer** use **Receiver Number 10** with **model match** so the Rekon ELRS profile (**MAVLink** on **SERIAL6**) cannot arm against the wrong EdgeTX model. Details: [Receiver](#receiver-matek-elrs-r24-td), **[ground-station.md](ground-station.md)**.

## ESC

**TBS Lucid 60A 3-6S AM32 4-in-1 ESC - Gorilla 39x16** -- [TBS](https://www.team-blacksheep.com/products/prod:lucid_4in1), [GetFPV 22303](https://www.getfpv.com/tbs-lucid-60a-3-6s-am-32-4-in-1-esc-gorilla-39x16.html). **AM32** firmware, target: `tbslu6s4in1`

### Firmware

* [AM32 Online Configurator](https://am32.ca/)
* [AM32 Firmware](https://github.com/am32-firmware/AM32)

**Flashed with stock AM32 v2.22** (2026-11-21), on the replacement ESC fitted after the
2026-11-07 crash, identical to the first. Stock leaves the per-ESC voltage and current
telemetry on the generic constants described below; nothing on the FC reads them, since the
battery monitor is the PM02D.

The first ESC: self-reported as F421, EEPROM v2, TBS_6S_4IN1_F421, version 2.16. Flashed v2.20
using the web configurator, pushed default config: EEPROM v3.

Settings (non-default):

* 900 KV, 14 poles
* Beeper volume 3
* Running brake level 9 for all that propeller inertia

**Calibrated current/voltage telemetry (custom build, first ESC only).** Stock `TBS_6S_4IN1_F421` leaves the
current/voltage constants on generic fallbacks that read badly here (voltage ~1.44x low; a
~80 A/ESC zero-throttle current phantom). Fixed with a 3-constant patch to `Inc/targets.h` built
from the v2.20 tag -- `TARGET_VOLTAGE_DIVIDER 158`, `CURRENT_OFFSET 1600`, `MILLIVOLT_PER_AMP 20`
(scale still generic) -- flashed to all 4 ESCs via ArduPilot passthrough (`SERVO_BLH_AUTO=1`).
Reproducible build env, patch, and hex: [`firmware/esc/` (coordinator)](../../firmware/esc/README.md). Full
derivation in [coordinator#117](https://github.com/symmatree/coordinator/issues/117).

### Hardware

* XT60 input from harness
* **1000 µF** Rubycon YXJ across input; motor leads; FC ribbon.

## Motors and props

**Motors:** **iFlight Helion 10 3110 900KV** (also sold as Xing2 3110 900KV). Datasheet PDF: [attachments/Helion-10-3110-900KV-EN.pdf](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/Helion-10-3110-900KV-EN.pdf).

**Props:** there is no single prop set -- several are on hand and swapped between flights. Which
sets exist is in [props.md](props.md); which one flew is in that flight's notes. Rotation
reference: [attachments/Multirotor_prop_direction_3DR.pdf](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/Multirotor_prop_direction_3DR.pdf).

### Motor lead connectors

The three motor leads on each arm go through an MR30, the three-pin connector, so a motor
can be swapped without desoldering at the ESC. The male side is toward the ESC, the power
source. The MR30s are soldered to the ESC's motor pads.

### Thrust and power (expected)

The table below is from the **Helion 3110 / 900KV** datasheet for **HQ 10 x 5 x 3** three-blade props at **~109 degC**.

| Throttle % | Voltage (V) | Current (A) | Thrust (g) | Power (W) | Efficiency (g/W) |
|------------|-------------|-------------|------------|-------------|-------------------|
| 50 | 24.91 | 9.95 | 789 | 247.9 | 3.18 |
| 60 | 24.36 | 16.38 | 1191 | 399.0 | 2.98 |
| 70 | 23.73 | 23.85 | 1639 | 566.0 | 2.90 |
| 80 | 23.18 | 34.58 | 2193 | 801.6 | 2.74 |
| 90 | 22.58 | 46.85 | 2768 | 1057.9 | 2.62 |
| 100 | 21.86 | 49.85 | 2906 | 1089.7 | 2.67 |

**Battery:** **GAONENG GNB 6S 22.2V 8000mAh 10C XT60 Li-ion** (Samsung 21700), model **GNB80006S10R** -- [manufacturer page](https://www.gaoneng.shop/products/gaoneng-gnb-6s-22-2v-8000mah-10c-xt60-li-ion-battery-made-with-samsung-21700). Continuous label **80 A**; current limiting in ArduPilot is still important (see [ardupilot.md](ardupilot.md)). Long design notes on C-rate and alternate packs live in the [build log](flight-platform-build-log.md).

## Receiver (Matek ELRS R24-TD)

**MATEKSYS ExpressLRS 2.4GHz True Diversity (ELRS R24-TD)** -- [manufacturer](https://www.mateksys.com/?portfolio=elrs-r24-td). Photos: [attachments/R24-TD_1.jpg](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/R24-TD_1.jpg), [attachments/R24-TD_3.jpg](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/R24-TD_3.jpg).

**Mount:** Starboard, behind/outboard of stack, just forward of Walksnail VTX, **VHB**. Antenna routing: see [flight-platform-build-log.md](flight-platform-build-log.md) (tail vertical between VTX V-antennas; horizontal on rear power zip-tie tail).

Connected to FC via 1.25mm JST pigtail to allow easier reflashing. **Powered from 4V5** (moved from 5V on 2026-07-27): the 4V5 rail lets the RX link on USB-only power, and moving it off the 5V rail also fixed the VTX-cold-boot ELRS web-flash issue (the RX was witnessing a 5V-rail boot transient -- see the RELAY4 note in [ardupilot.md](ardupilot.md) and the power rails table above).

**WiFi / OTA:** Receiver on **ExpressLRS 3.6.3**, joined to **house WiFi** for Web UI and updates. LAN address **10.0.4.65** (DHCP reservation; hostname **rekon-rx.local.symmatree.com**). Summary: [rekon-rx](https://github.com/symmatree/fables/blob/main/kb/rekon-rx.md).

**ArduPilot / ELRS:** [ardupilot.md](ardupilot.md). **Ground radio:** [ground-station.md](ground-station.md).

3.6.3 Firmware flashed with Serial, w/ receiver baud override to 460800 in Compatibility Options.

In WebUI, checked Enabled Model Match, set id 10.

From LUA:

`RM RP4TD 2400`

* Protocol MAVLink
* Target SysId: 1
* Source SysId: 255
* Rx Mode: Diversity
* Tlm power: MatchTX
* 3.6.3 288efe

From WebUI:

* Serial protocol: MAVLINK
* Model match: enabled, id 10
* Force telemetry off: unchecked

## FPV (Walksnail Avatar HD Pro Kit)

**Caddx / Walksnail Avatar HD Pro Kit - 32GB w/ Dual Antennas** -- [product page](https://www.caddxfpv.com/products/walksnail-avatar-hd-pro-kit-dual-antenna). Local docs: [attachments/walksnail-vtx.webp](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/walksnail-vtx.webp), [attachments/Avatar_V2_DUAL_kit_Quickstart_Guide.pdf](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/Avatar_V2_DUAL_kit_Quickstart_Guide.pdf), [attachments/Goggles_X_User_Manual_EN_V1.2.pdf](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/Goggles_X_User_Manual_EN_V1.2.pdf).

Direct soldered provided pigtail (plug on VTX): **TX3/RX3** for MSP DisplayPort; Lucid **9 V @ 2A** BEC.

**Open: heavy pixelation investigation (2026-07).** Symptom is macroblocking on the goggle feed (digital link -- not analog static). Bench view at **unarmed / low TX power** was **clean**, which clears the encoder/camera/sensor and the short-duration case, but does **not** exercise the two prime suspects, both of which only appear armed/outdoors:

- **Power / brownout at full TX.** The VTX runs off a **9 V @ 2A = 18 W** BEC; a Walksnail Avatar HD Pro at high TX power + recording can approach that ceiling. If it's marginal, expect macroblocking that **tracks throttle** (pack sag) or steps with **TX power level** -- not with range.
- **Thermal throttling.** Full TX power = more heat; degradation that **grows over a soak** while stationary points here. (Bench thermal protection: `RELAY4_DEFAULT=0` leaves the VTX cold at boot, and SA / airflow manage it otherwise -- see [ardupilot.md](ardupilot.md).)

Test-flight read (arm -> throttle up -> hover): if pixelation **correlates with throttle / TX power** -> power or ESC EMI; if it's **constant or grows with time-on** -> thermal or RF link. Vibration under motors is also the most likely thing to re-open a marginal **micro-U.FL** VTX antenna in the crowded rear bay (antennas were reseated this session -- the hoped-for fix). Interference from the Coordinator / Pi Zero / USB hub was ruled out **at idle** only; the OAK-D on **USB3** is a broadband noise source that needs a pass with the VIO stack **actively streaming**, not just powered.

## GNSS and compass (Holybro F9P Rover Lite)

* **Module:** Holybro **F9P Rover Lite** (ZED-F9P); **adapter board** to **4-pin UART + 5 V** and **2-pin I2C (SCL/SDA)**; optional **USB-UART** dongle or **Holybro USB-C** for u-center on the bench.
* **FC UART:** **SERIAL2** (3.3 V RX/TX) -- match `SERIAL2_*` and module baud after bench (**A**). (The F9P sits on the old M100 port SERIAL2; the earlier SERIAL7 plan was abandoned. Matches the serial table above and [ardupilot.md](ardupilot.md).)
* **RTCM corrections path:** Base station -> ntrip (tiles) -> mavproxy (tiles) -> house WiFi -> `boxer-txbp` backpack (UDP) -> ELRS MAVLink uplink -> ArduPilot -> `GPS_RTCM_DATA` forwarded to the F9P on SERIAL2. Current Rekon profile is **333 Hz Full, 1:2 telemetry** with about **13211 baud** telemetry budget reported on the radio.

RTCM messages set in [tiles](https://github.com/symmatree/tiles/pull/516) to `1005(10),1074,1084,1094,1124,1230(10)`

**Canonical:** coordinator [`docs/rtk-corrections-path.md`](../../docs/rtk-corrections-path.md) -- full path, rates, and the leading no-RTK-failure theory.

## Rangefinder

**Benewake TFS20-L, not installed.** When it was connected it was not detected and, as he
recalls, took the I2C bus down with it. On the bench on 2026-11-29, wired as the table below with
pins 5 and 6 to ground, it ranged over UART into Benewake's test app, and its firmware is at or
above the version I2C needs. It is tied under the right-front arm, 75 mm forward, 150 mm right and 30 mm below the FC.
ArduPilot params: [ardupilot.md](ardupilot.md).

**Pins**, from the [Benewake datasheet](https://en.benewake.com/uploadfiles/2025/01/20250102154229309.pdf)
(REV 01/09/2024, section 2.1) and, for pin 2, a second Benewake document, on a 0.8 mm 6-pin
WF08006-01207:

| pin | function |
|---|---|
| 1 | 3V3 laser supply |
| 2 | 3V3 |
| 3 | UART TX / I2C SDA |
| 4 | UART RX / I2C SCL |
| 5 | mode strap, read at power-on: grounded is UART; a 4.7k pull-up or floating is I2C |
| 6 | GND |

Supply 3.3 V +/-9%, 130 mA peak; logic LVTTL 3.3 V. UART defaults to 115200 8N1, sending 9-byte
frames (`59 59`, distance cm, strength, temperature, checksum) at 100 Hz. I2C is up to 400 kHz at
default address 0x10 and needs sensor firmware V1.4.6 or later. A powered unit shows a faint red
light in the transmitting lens.

The breakout on the connection path below ties pin 5 to pin 1 through a resistor and jumpers pin 6
to pin 2.

Connection path (to deal with tricky, small-pitch surface-mount interface):

* A06SUR06SUR32W152B 6" 06SUR-32S - to - 06SUR32S jumper wire
* BM06B-SURS-TF Conn Header SMD 6POS 0.8mm
* PA0101 LGA-14 to DIP-14 SMT Adapter ([ProtoAdvantage](https://www.proto-advantage.com)) - cut in half to be a 6-pin 0.8mm to 2.54mm pitch changer
* soldered patch cables to FC

## Buzzer and power accessories

**GEPRC Super Buzzer** -- FC buzzer pads to the buzzer through the **provided plug pigtail** (connectorized, not bare splice). **Port** frame side, mirror of RX placement, VHB, button reachable. **Working** (audible when the radio/FC path triggers it).

## Batteries

**Primary flight pack:** **GAONENG GNB 6S 22.2V 8000mAh 10C XT60 Li-ion** (Samsung 21700), **GNB80006S10R** -- link above; ~904 g, XT60.

**iFlight XT60 Anti Spark Filter Module** -- inline XT60 [attachments/Anti%20Spark%20Filter%20Instruction_20240918.pdf](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/Anti%20Spark%20Filter%20Instruction_20240918.pdf). Always plug / unplug the battery side of this module.
