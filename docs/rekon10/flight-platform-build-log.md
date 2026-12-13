# Flight platform build log

[Back to index](README.md) | [As-built flight platform](flight-platform.md) | [ArduPilot configuration](ardupilot.md)

Chronological notes: Gorilla drilling, stack iterations, bench bring-up, and wiring discovery. **Canonical wiring, serial map, and final FC/ESC stack recipe** are in [flight-platform.md](flight-platform.md). **ArduPilot parameters** are in [ardupilot.md](ardupilot.md) and [`ardupilot/`](../../ardupilot/README.md).

**Bring-up phases:** Cursor plan `~/.cursor/plans/rekon_flight_stack_bring-up_b564811b.plan.md`.

### Mission Planner config (early notes)

Flashed latest

* Frame type V (deadcat) - but Gemini argues this should be X even so. NEED TO VERIFY.
* Performed 3-axis accelerometer config. Note that the main image in the Lucid manual is misleading, the FC is upside down as pictured. The "V" on the side with the pads should be up, not the electronics.

## Physical Stackup (exploration)

Damn Gorilla mount makes this messy. Simplest stack with clearance for everything is 3mm proud and would require maybe 1mm of clearance above it. The top plate is 3.25mm thick; I need to capture the camera verticals (they mate into slots) so either I build an adapter for them, or I can shim at most maybe 2mm to still capture a little.

The too-tall-but-with-clearance stackup:

* Short screws through carbon fiber into bottom adapters. Washers under their heads for both standoff and carbon nicety.
* M2x16 countersunk going upward through Gorilla-spaced holes
* ESC sits on those
* Washer then nut on each M2, followed by second (top) adapter, then another washer and nut. (Top washer required because we're going over a countersunk hole with a flat nut)
* Bolt coming DOWN to 30.5mm holes in the second adapter. From top down: button-head, isolation bobbin, nut (spacer), 30.5mm-spaced holes in adapter

Motivation:

* Bottom adapter almost touches the motor solder-points from below so we must solder ESC from above
* Nut-and-washer spacer on ESC before second adapter gives generous standoff on top for soldering to ESC
* Nut on 30.5mm adapter lifts FC ports out of conflict with M2 nuts and extra bolt length

Each gorilla adapter is approx 4.5mm vertically.

Having ESC with M1 to back-right (Betaflight convention) puts the gorilla "long axis" fore-and-aft, which isn't great (less clearance for a capacitor, for one thing) but rotating 90 puts the USB port right on top of a bolt. We could avoid THAT if we used a countersunk bolt coming down from above, but then it's unclear what would capture its threads at the bottom. I guess we could drill gorilla holes through the frame, so it could go down to a nut on the outside. If we did that we could actually drop the bottom adapter and probably save some height with a shorter standoff than the adapter ends up being.

CHOSEN: So option 1a: ESC with long axis side-to-side. drill gorilla holes, screw going down through top adapter, esc, nut/washers for spacing, carbon fiber, washer, nut. Solder motors to underside of ESC since the adapter wouldn't be blocking them. Would save a little on the underside (from 4.5mm of standoff to just enough for solder and breathing). Would save 2mm of spacer on top of ESC. FC could save another 2-2.5mm with removed spacers since USB would be over countersunk not bolt.

IMPOSSIBLE: Option 1b: ESC with long axis fore-and-aft, drill gorilla holes. Same but CAN (plastic) becomes limit instead of USB. Doesn't work because the holes would fall in a cutout in the existing panel.

NO: Option 2: Don't drill holes. Hmm. ESC long-axis fore-and-aft. Remove nut spacer between adapters, maybe 2 washers instead. Skip washer on top of adapter. Trim adapter bolts down slightly to flush. Shim FC up until CAN plastic is JUST clear of adapter and doesn't transmit vibration. Okay experimentally this requires 4 washers under each bobbin; with 3 the CAN plug grounds out and the VTX is fully inaccessible. So 4 washers rather than 1x 2.5mm nut, very much a wash I'm afraid.

----

## Practical build log

**Bring-up safety:** Keep **props off** until the bring-up plan calls for props (hover). Phased execution and params: Cursor plan `rekon_flight_stack_bring-up_b564811b.plan.md` (not duplicated in a second checklist file in this repo).

### Gorilla holes (curse you TBS)

* Dismounted top plate, standoffs, unscrewed mid plate from arms (total disassembly basically except for the Walksnail mount).
* Tape over the upper side of the middle plate, cut out little holes for the existing screws to avoid fouling the threads
* Screwed the adapters on, mounted side-to-side
* 2mm transfer punch fit very nicely through the threaded adapter holes. Did NOT hammer it, just spun it around a few times to mark the masking tape.
* Removed adapters, mounted on drill press table on top of a scrap of sacrificial 1/8 plywood I had around (and sanded down lightly just to even it out a little)
* Clamped at both ends against wooden blocks under the table and the masking tape-covered CF on top.
* Walked the drill press belt up to the top speed, around 3k rpm I believe
* Chucked the tiny 1/8" shaft end 2.2mm carbide cutter, slid the plate around to get it perfectly lined up with the pinprick in the masking tape
* Added a drop of distilled water using an oral syringe (this squirted more than I meant, all four times!) for cooling
* Pecked my way through until I could feel the change to wood
* Unclamped, wiped off the carbon slurry from the board and the backing plate
* Repeat for the other 3 holes

This worked very nicely. One hole had very slight tearout around the edges, you can feel a ridge on one side of the hole and just see it, but it's negligible and would disappear under a bolthead or washer. I think that was one of the last holes and I probably increased my drilling speed. I could also use hardboard as I planned, the hard smooth surface might give a tighter backing than the slightly rough plywood, but I didn't want to break up a big sheet which is all I had around. Also possibly tape on the backside as well, or a deep-throated clamp that could bear closer to the actual point of drilling. (My clamps that are small enough for their feet to not interfere with the drill press, and their heads to fit between the table and bench, are all too short to reach the center of the table, though they were pretty close.)

### Remounting

With the holes drilled I did a dry fit. The first pass was too tall, recording here for reference:

#### TOO TALL SETUP

The ESC part of the stack:

* countersunk M2x14 coming down through the upper 30.5mm adapter (the M2 holes are unthreaded)
* no washer, straight on the ESC board
* nut, washer, nut, washer as a spacing and load distribution stack
* Mid-plate of the frame (carbon fiber)
* washer, nut
* approx 1-2 threads exposed

Resulting character:

* This is mounted with the motor pads on the front and back of the ESC
* Battery and capacitor come off the right side, FC connector on the LHS
* 4mm of clearance between floor and lower motor pads
* There's a "cellar" hole (probably for bottom-mounted battery connector?) with a little clearance on the forward side, but the rear edge is even with the edge of the ESC so anything using that to go under the ESC would be right against the motor wires if not interfering with them. So we probably need to route everything around the standoffs and not over or under the stack.

I believe this is an M14 if that counts threaded depth but not the countersink, which seems right.

The 2x nut, 2x washer tier was to space the underside of the ESC up enough to allow motor wires to the bottom side pads, since the adapter blocks the topside pads for one pad of each motor. We *could* put just those on the bottom and the middle ones on top but that would require clearance on both sides so I'll do the soldering carefully instead.

With the adapter used as intended this way, the Gorilla-hole top is basically flush (some of the bolts don't sit down fully in the countersink is all). The other holes (30.5mm) are threaded so we can build from the top unlike the earlier awkward sandwich.

FC mounting:

* M3x12 coming down through the isolation bobbins
* 3x M3 washers as spacers
* into threaded adapters
* bolts end up 1/2 to 1 thread exposed
* bolts are clear of the motor pads but close; any shorter stack should consider M3x10 instead, or just grinding off like 1mm

The USB-C port is the closest-to-interfering on the bottom of the FC. With the 3x washers on each post, it has 1.4mm of free air over the metal adapter. (I'm not worried about electrical connection, since it should be grounded anyway, but I don't want it to transmit vibration.) I do actually bottom out against the adapter when I try to plug in, Google believes we have to either back off the bolts to allow access or use a slim-line adapter, since not enough will fit. But it shouldn't pass vibration at least.

The 3 washers are providing 1.7mm of height.

Net-net, this gets me to 20mm of total height to the top of the button-head M3s. The "20mm" standoffs are measuring at 19.8mm which is why this was still grounding out. We need to recover a little more height.

----

#### Planned Just Right stack

ESC: we had 4mm of space directly coming from 2x M2 washer and 2x M2 nut. Measured separately

* M3 washer 0.5mm
* M3 nut 1.7mm

I don't think the washer is REQUIRED for mating to the CF, we have the nut which is reasonably large, and it's not balsa or something that would crush. So options are

* Keep 2 nuts, 3-3.2mm total
* 1 nut + 1 washer, 2mm total
* 1 nut + 2 washers, 2.5mm total

The motor wires are **1.5 mm** with at least a little **solder** on top, plus **Kapton** over the joint (roughly the same **extra thickness** we would have budgeted for **conformal**). So a **2 mm** ESC spacer tier (**1 nut + 1 washer**) is **probably too tight in height** for wire + solder + that insulation stack -- **2.5 mm** might fit; **3--3.2 mm** hopefully not needed.

Savings: 1mm?

FC: three washers isn't enough for the USB to be usable but it's too much for the stack. It protrudes below the bobbins so we need SOME. Measured at 1.4mm of space with 1.7mm of spacers (since it extends past). We definitely don't need this much space, 2 washers is the conservative choice. We might need to drop to M3x10 for the bolts so they don't protrude.

That would save 0.6mm (1 FC washer) + 1.7mm (1 ESC nut) which ought to be enough maybe. We could try to eke out an ESC washer as well, or a second FC washer, but both are getting riskier. **Kapton** on the frame and over ESC joints adds dielectric clearance **without** cure time or solvent trapped under compression; tradeoffs are **tape edges**, possible **lift**, and **abrasion** in service vs a bonded coating.

**Insulation / assembly sequence (as adopted -- Kapton, not conformal):** Solder motor leads to the **underside** ESC pads with **minimum** joint height (good wetting, no cold blobs). **Kapton:** apply **narrow** strips covering **top and bottom** of the motor pad areas on the ESC (joints and adjacent pad metal) after a **superficial isopropyl** clean. Add **Kapton on the mid plate** over **most of the ESC footprint** where conductors could otherwise bear on carbon fiber. Add **Kapton on the underside of the top plate** over the zone that sits above **FC connectors / solder-side** clearance concerns. **Optional once the FC is fully wired:** Kapton on the **top** of the FC -- on the Lucid the **top is mostly a flat pad field** (active parts on the **underside**), so this is mainly dielectric vs the carbon plate; still **do not cover** any **baro vent / foam** path if it appears on that face.

**Notes:** Treat tape as **backup** insulation, not a license for zero clearance -- peeled edges and vibration can still expose copper. Press tape down well; do not bury connectors you must probe or unplug. Bench **continuity** from each phase to frame before flight if stack clearance stays tight.

### Dry-fit: reduced washer stack clears top plate (no shims)

Dry-fit verified that **two M3 washers under the FC** and **two M2 washers plus one M2 nut under the ESC** leave enough vertical room that the **top plate fits without any shims**. This aligns with the "Just Right" direction (fewer spacers than the earlier too-tall stack).

**Still open:** Final **fully wired** check that **FC leads, battery, and signal harness** clear the plate and standoffs (motor wires now in place with **Kapton**). Height clearance alone never proved routing.

### ESC bulk capacitor (50 V, 1000 µF) and battery pads

Used the **physically larger** **Rubycon YXJ** 50 V 1000 µF electrolytic (**YXJ** on the can), **16 x 25 mm**, **0.032 Ω** ESR per datasheet / supplier listing (treated as the **better / more reputable** option in the parts bin).

* Cut the capacitor leads **short**.
* **28 AWG** pigtails: stripped about **7 mm**, wrapped around the remaining cap leg, soldered, then **heat-shrink** up to the insulated part of the pigtail.
* Other end of each pigtail trimmed to about **1 cm**, routed so that end sat **under the main battery leads** while those were soldered to the ESC (shared pad / joint, not a separate guess at a stress point).

### Frame: arms, mid-plate, motors (first mount)

Reassembled **arms and mid-plate**, then mounted **motors for the first time**. Used the **fore-and-aft struts** to tie the arms on each side; that **locked the geometry** together with the **two through-bolts per arm** clamping each arm between **bottom and mid plate**.

**Threadlocker:** One drop of **blue (removable) Loctite** on **every** frame and **motor mount** bolt. **Not** used on **propeller** hardware. After **overnight** cure, expectation is **negligible** continued off-gassing near props vs the amount that would matter for prop plastic or balance.

### Soldering station: Hakko FX-888D calibration mistake (battery leads)

While attempting to solder **battery leads** to the ESC, the iron was used with a **wrong calibration entry** (a known foot-gun on the FX-888D UI): instead of **changing the set temperature** to ~842 F, **calibration was used to assert the tip was already at 842 F** while the display still showed something like **750 F** (true tip temperature likely lower still, e.g. ~650 F, not rigorously measured). After correcting the **set temp** back toward 842 F, behavior was still untrusted because the **calibration offset** remained wrong.

**Resolution (done):** **Factory default reset**; station now used in **Celsius** at **440 C** for large pads. **Wetting improved a lot** for battery and motor work -- **not perfect, acceptable** for the build.

**Archival (pre-reset planning):** Optional inverse-calibration hedge if reset had cleared **settings** but not **tip offset**; **IR gun** unreliable on shiny tips without emissivity / matte target; **DMM thermocouple** only within probe **max temp** and good contact.

### Solder and flux (vendors) + poor wetting on battery pads

**Suppliers / products (for anyone matching this setup):**

* **Solder:** Maiyum **63/37** tin-lead, **rosin core**, **0.8 mm** diameter.
* **Flux:** Chip Quik **CQ4LF** liquid flux, **no-clean**, pen applicator.
* **Also on hand:** Several-year-old **rosin** flux in a **needle** bottle -- may be past best performance if solvents crept out or the resin oxidized; treat as **backup** until checked (flow, smell, residue) or replaced.

**Iron:** Hakko FX-888D with a **relatively large chisel** tip; not really **angled** to maximize flat contact, but a **small solder bridge** on the tip is used to **conduct heat** into the joint (normal habit).

**What went wrong (battery leads / large ESC pads):** Solder **would melt** but did **not wet or adhere** properly to the pad: could **tin** the pad yet still **scrape** the metal off with the iron as if the joint were **slushy** rather than fluid and shiny. Adding the **leads**, the wire solder and pad solder did **not merge** -- the leads **sat** on the pad, heat could be applied, but releasing **iron pressure** lifted the wire instead of leaving a **single frozen fillet**. Likely contributors: **miscalibrated / low actual tip temperature**, marginal **thermal coupling** (chisel angle / pad mass), and possibly **flux** or **pad finish**.

**After factory reset and ~440 C:** wetting **much better**; joints **usable** though not **showroom** quality.

### Motors to ESC and Kapton isolation (build progress)

With the iron trusted again: **motor wires** soldered to the **underside** ESC pads, then **superficial isopropyl** cleanup. **Narrow Kapton** over the **top and bottom** of the motor pad regions on the board. **Kapton on the mid plate** under **most of the ESC footprint**. **Kapton on the underside of the top plate** where **FC-side connectors and leads** need clearance from carbon. **Conformal coating** dropped for this stack in favor of the tape approach (see **Insulation / assembly sequence** under *Planned Just Right stack* above).

### Battery to ESC, FC ribbon, USB bring-up; VBatt multimeter mistake; checks

**Stack power:** Battery into ESC (with bulk cap and **female XT60** on leads per earlier log), FC connected to ESC ribbon, **USB** to PC. Mission Planner connects; **IMU0 / IMU1** messages appear as expected.

**Baro:** Flight Data > Messages may **not** print **DPS310** / **DPS368** by name; baro still OK if **altitude** responds (e.g. light puff on baro port) or **SCALED_PRESSURE** in MAVLink Inspector updates.

**VBatt calibration:** Used MP battery calibration vs multimeter reading; **`BATT_VOLT_MULT`** moved from **11** to **10.8903**.

**Multimeter accident (VBatt pads, wrong mode):** Intended **VBatt** vs adjacent **GND** on the FC; meter was in **ohms / resistance** mode instead of **DC voltage**. **Spark** and **soot / charring**: heavy on **SDA-2** (I2C2 data), and on the **GND** that shares the **470 uF VBatt cap** land (lost some solder on that GND; joint still serviceable -- **reflow** GND cap when convenient).

**Verification after fixing the meter:** Unplugged, confirmed pack voltage in **DC V**, reconnected battery + USB. FC **appears normal** in MP.

**I2C checks (idle, no device on I2C2 yet):** **SDA-2**, **SCL-2**, **SDA-1**, **SCL-1** all read **~3.3 V** vs GND (same as each other). Soot on **SDA-2** masked the reading until cleaned through; finish with **IPA** and gentle brushing rather than scraping, before any wire goes to **I2C2**.

**HD VTX / DJI-style pigtail (Lucid, wire order + power + Walksnail):** Order is along the **ribbon from the wire that sits furthest from the molded connector corner to the wire at the corner** (avoids ambiguous left/right on top vs bottom of the board).

| # (far to corner) | Signal | Insulation color |
|-------------------|--------|------------------|
| 1 | **VSW** (switched rail; **not** a simple **9 V** BEC in this measurement) | red |
| 2 | GND | black |
| 3 | **TX3** (MSP DisplayPort, FC transmits) | white |
| 4 | **RX3** (MSP DisplayPort, FC receives) | grey |
| 5 | GND | brown |
| 6 | **RX1** (S.Bus) | yellow |

**Measured (cut pigtail, strip red + black, FC on battery):** Red behaved as **VSW**, **not** as stable **~9 V** suitable for naive Walksnail power. Using the DJI ribbon would have meant **only two** wires were realistically usable for a clean Walksnail hookup without relay / GPIO games, so the **Lucid DJI pigtail was not used** for the VTX.

**As built:** **Walksnail kit pigtail** (**JST** lead) **soldered straight to the FC** (appropriate **power + GND** and **UART3** / **TX3-RX3** pads) instead of splicing two wires into the DJI harness.

**Walksnail VTX pigtail (factory diagram):** Power **red**, **GND** black. UART: **white** = **UART RX** (to **FC TX**), **grey** = **UART TX** (to **FC RX**). When using **FC UART3** pads, **white-white** and **grey-grey** to Lucid **TX3**/**RX3** if colors align. Diagram: [attachments/walksnail-vtx.webp](https://github.com/symmatree/fables/blob/main/Drones/rekon10/attachments/walksnail-vtx.webp). Swap TX/RX if MSP/OSD is dead. Kit and goggles PDFs: [flight-platform.md](flight-platform.md#fpv-walksnail-avatar-hd-pro-kit).

**Unused / spare:** Lucid **DJI-style** ribbon (cut or left unterminated for VTX). On that harness, **RX1 / S.Bus** (yellow) and extra **GND** (brown) were already irrelevant to Walksnail; cap or heat-shrink if the tail remains in the build.

### M100 Pro GPS, FC mount, ELRS antennas, rangefinder deferred

**Superseded (GNSS plan):** The airframe now targets a single **Holybro F9P Rover Lite** on the mast in place of this module, with no second mission GPS. The F9P sits on **SERIAL2** (the old M100 port); see [flight-platform.md](flight-platform.md) and [ardupilot.md](ardupilot.md). The notes below are **historical** bring-up for the M100 on **SERIAL2**.

**HGLRC M100 Pro harness:** The **insulation color order along the cable does not match** the connector **pin order** in the HGLRC manual (which agrees with the labels on the board). Colors are in reverse order, esp black and red are NOT power.

**Compass (USB-only bench, Mission Planner):** **I2C1** -- **QMC5883L** at **13** (**0x0D**). **Setup > Mandatory Hardware > Compass** -- **Onboard Magnetic Calibration**, **Default** fitness, bench rotation; MP **accepted**, **reboot**. **Yaw270** autodetected.

**GPS (USB, indoor bench):** **Kitchen table**, near windows, **another floor + attic** above (weak sky). Map: credible lat/lon. **gpsstatus=3**, **gpshdop=1**, **gpsh_acc=0.704**, **gpsv_acc=1.037**, **gpsvel_acc=0.05** -- **UART2** / **M100** / ArduPilot GPS path OK.

**GPS time / RTC (observed):** **Full Parameter List** **gps-time** shows **1970** (diagnostic). **SYSTEM_TIME** MAVLink: same stuck epoch; **time_boot_ms** advances. **BRD_RTC_TYPES** at stock (**GPS** bit set).

**ArduPilot Copter 4.6.3 reference (why RTC may stay unset despite 3D):** [send_mavlink_gps_raw](https://github.com/ArduPilot/ardupilot/blob/Copter-4.6.3/libraries/AP_GPS/AP_GPS.cpp) (~L1384--1387): **GPS_RAW_INT.time_usec** = **`last_fix_time_ms*1000`** (boot-relative, not Unix). [update_instance](https://github.com/ArduPilot/ardupilot/blob/Copter-4.6.3/libraries/AP_GPS/AP_GPS.cpp) (~L984--990) + [time_epoch_usec](https://github.com/ArduPilot/ardupilot/blob/Copter-4.6.3/libraries/AP_GPS/AP_GPS.cpp): **`set_utc_usec`** only if 3D and **`time_epoch_usec()!=0`**; needs **`time_week!=0`**. [UBLOX PVT / TIMEGPS](https://github.com/ArduPilot/ardupilot/blob/Copter-4.6.3/libraries/AP_GPS/AP_GPS_UBLOX.cpp) (~L1743--1768): **`time_week`** from **NAV-TIMEGPS** when **`valid & 0x02`** (u-blox **weekValid**); **NAV-PVT** sets iTOW / **`time_week_ms`**, not **`time_week`**. [AP_RTC::set_utc_usec](https://github.com/ArduPilot/ardupilot/blob/Copter-4.6.3/libraries/AP_RTC/AP_RTC.cpp) (~L54, ~L77): rejects UTC before **2022-01-01**. **Next:** **NAV-TIMEGPS** on UART, **`valid`** includes **0x02**.

**Time sync:** **Not** treating **"push time from Mission Planner / GCS each session"** as an acceptable end state (session-dependent, behavior changes with vs without laptop). **Current:** RTC still unset on this bench setup (see above). **Payload plan (post-M100):** shared [**DS3234**](https://www.sparkfun.com/sparkfun-deadon-rtc-breakout-ds3234.html) **SQW** for multicamera PPS; discipline from GNSS when available ([central-hub.md](central-hub.md), [campod.md](../campod.md)) -- not documented here as built.

**Power:** M100 Pro is wired to the Lucid **4V5** rail (not **5V**) after checking it is within the module **3.6--5.5 V** input spec. This means it can get a **GPS fix from USB-only** FC power (no main flight battery).

**FC:** Board **secured** in final stack position (mounting complete for flight stack wiring phase).

**ELRS R24-TD antennas:** One **vertical** at the **tail**, placed **between** the two **V-shaped Walksnail VTX** antennas. Second **horizontal** out the **side**, mounted on the **tail** of the **zip tie** that **strain-relieves** the **rear power lead** to the **rear standoff**. **Board mount:** starboard, behind/outboard of stack, ahead of VTX, **VHB** -- see [flight-platform.md](flight-platform.md#receiver-matek-elrs-r24-td).

**GEPRC Super Buzzer:** Port side, symmetric to RX, **VHB**, button reachable -- see [flight-platform.md](flight-platform.md#buzzer-and-power-accessories).

**Rangefinder (TFS20-L):** **Not soldered yet.** Factory leads are **very fine** with an outer that feels almost **woven**; **insulation does not strip** cleanly like normal hookup wire (hard to separate jacket from conductor without damage). Defer until a workable technique (hot strip, chemical, replacement pigtail, or vendor guidance). When installed, params in [ardupilot.md](ardupilot.md).

Later: when it was first connected it was not detected and, as he recalls, took the I2C bus
down with it. On the bench on 2026-11-29, with pins 5 and 6 to ground, it ranged over UART into
Benewake's test app.

### Matek ELRS R24-TD: firmware 3.6.3 and house WiFi (2026-04-15)

Updated the **Matek R24-TD** to **ExpressLRS 3.6.3** and got it onto **house WiFi** (connection had been **fragile** earlier, so minimal churn on the network side). **DHCP reservation** at **10.0.4.65** -- awkwardly **in the middle of the LAN range**, but chosen to **avoid reworking** addressing while things were still touchy. DNS name **rekon-rx.local.symmatree.com** points at that address. Public kb stub: [rekon-rx](https://github.com/symmatree/fables/blob/main/kb/rekon-rx.md).

### RC link breakthrough after FT232H reflash + parameter churn (2026-04-17)

Reflashed the **Matek R24-TD** over USB using an **FT232H**, then iterated through ELRS / ArduPilot parameter tweaks and telemetry discovery work.

Also ran the Boxer's own **on-radio calibration** flow this morning (internal stick/pot calibration). This explains the `config/RADIO/radio.yml` calibration deltas; those edits are **radio-local calibration state**, not direct RF-link behavior changes. That handset calibration was done before Mission Planner FC-side radio calibration.

Observed result: Mission Planner **Radio Calibration** now shows **green moving channel bars** for the Rekon10 model (first successful FC-side RC input indication in this build thread).

Current interpretation: RF link quality had improved earlier (including better dual-antenna behavior after physical rework), but this step is the first clear confirmation that RC data reaches the FC.

### First flight (2026-04-19): outdoor hop, mishap, log alignment

**Preflight / mode:** **Loiter** would not arm (GPS / pre-arm unhappy despite a **3D**-class indication on the HUD at times). Flew in **Stabilize**; the **DataFlash** `MODE` line at arm matches **ModeNum 0** for the powered segment, with **no mode change** during the hop.

**What happened (pilot + DVR + attitude log):** After arm, roughly **four seconds** of mostly straight climb, a **slight right** tendency, then a **strong right bank** on the order of **sixty degrees** while **roll and pitch sticks stayed flat** in `RCIN` (**C1**/**C2** on trim). A few seconds later the craft was **lower bank** but **picking up sideways speed and height**; the pilot **disarmed in the air**. DVR: **sharp forward tumble** (nose through vertical), a **brief upright** moment, then **on edge in mud** with **props buried**.

**Log artifact:** Mission Planner **DataFlash download** over USB (no SD pull). On-disk name reflected unset RTC (**`1980-01-12 14-29-50.bin`**). **Armed segment ~7.6 s** in that file.

**Explanation (as far as the log goes, not a court verdict):** This does **not** look like **pilot roll or pitch stick** driving the event: **`ATT.DesRoll`** (radians in the log; **~56 deg** at the spike) **does not** line up with **flat `RCIN.C1`**. **`ATT.Roll`** then runs out to **~80 deg** while **`DesRoll`** is already back near **zero** -- **attitude diverging from commanded lean**, not a sustained stick command. Around that same era, **`XKF4`** shows the **`GPS` diagnostic field** stepping **8 -> 0** on both EKF cores with **`SV` rising** -- **EKF / GPS trust or validity changed hard at essentially the same time** as the large **`DesRoll`** spike. **`MSG`** in the same session includes **EKF3 mag / yaw alignment** traffic, consistent with **compass / yaw / estimator stress**, not a clean GNSS story.

**Hypothesis (explicitly uncertain):** The stack may have **acquired a fix or finished a configuring path**, **or** a **timeout / autoconfig path failed**; **either way**, a **sudden change in whether GPS data is treated as valid for the EKF** is **plausible** and matches the **`GPS` field in `XKF4` flipping to zero** at the spike. **Loiter was already locking you out**, so **deep GPS diagnosis did not happen in the field** -- that stays **bench work (P6 and P7)**.

**Multi-axis desired attitude at the DesRoll spike:** On the **`ATT` sample at peak `|DesRoll|`**, **`DesRoll`** is about **+56 deg** (from radians in the `.bin`) while **`DesPitch`** is about **-11 deg** -- **roll and pitch demands do not line up as a single coordinated bank**, which fits **haywire** feel. **`DesYaw`** in **`ATT`** is a **yaw angle / heading-style field (degrees)**, not the same kind of **body lean** as **`DesRoll` / `DesPitch`**; treat **yaw** next to them as **heading solution churn**, not a third **stick-rate** axis unless you also check **`RATE`** or **RC yaw**.

**GNSS quality over the armed segment (same log):** **`GPS` `NSats`** ranges **10 to 17**; **`HDop`** ranges **1.82 to 4.02** -- consistent with **satellite count dropping** and **HDOP rising** at times during the hop, even if a single 100 ms slice near the spike can look flat.

**VIBE:** In flight, **motor-related vibration** tends to look **similar across axes** and **between IMU0 and IMU1**. The **ground impact** reads as a **directional** impulse (one horizontal axis and **Z** dominate briefly) rather than **uniform** prop energy -- useful contrast when scanning **`VIBE`** for **flight vs crash**.

**Damage:** **Mud on props**; no broader airframe note from this flight.

**Longer log narrative:** Detailed **PreArm chain**, plots, and verdict for first-flight analysis stay in this build log unless moved to a dedicated runbook later.

### Tuning flights (2026-05-29 to 2026-06-16)

HQProp 3-bladed props were fine with the default tune, the only downside was a "chirp" on certain attitude changes. This is the 5/29 6pm flight.

Airscrew 2-bladed props showed substantial oscillation in stabilize mode, visible and audible. This is the 5/31 morning flight.

Reverting INS filter settings to [this commit](https://github.com/symmatree/fables/commit/7553a7698d2c789b8b7906041552deec3c3070be) got me back to slightly chirpy flight, still with the two-bladed prop. This is the 5/31 afternoon flight.

----

Subsequent 2-bladed flight lost control and crashed; follow-up (perhaps with
loose prop) spin in flat circles until it completely augured in and broke a
2-bladed prop, so we're back to the 3-bladed HQProp ones again.

----

26-06-08

Steady hover flight, althold and loiter:

* Checked RATE outputs for oscillation per [methodic](https://ardupilot.github.io/MethodicConfigurator/TUNING_GUIDE_ArduCopter.html#711-check-for-motor-output-oscillation)
* Ditto the RATE Des (desired) no visible oscillations
* The ESC RPM values are pretty clean, they hunt up and down a little but it doesn't look like oscillation as such.
* Motor temps seem fine; starting around 35 degrees and slowly going up to 50C (122F)
* One weird thing: two motors are about 5300 RPM and two are at maybe 6100. I suspect this is fore/aft imbalance forcing uneven speeds to stay level.
* PM group: Zero long loops, rock solid at 400 Hz main loop rate.
* VIBE: VibeX is 3-6, VibeY is 2-5. VibeZ is 3-6 except a big spike at touchdown during landing. The guidance from [methodic docs](https://ardupilot.github.io/MethodicConfigurator/TUNING_GUIDE_ArduCopter.html#81-notch-filter-calibration) is

> According to common ArduPilot forum knowledge, and quoting @xfacta:
> Vibrations over 30 are very bad
> Vibrations over 20 are causing issues even if you don’t know it yet
> Vibrations over 15 are in a grey area - it could go either way - check clipping, it must be zero
> Vibrations below 10 are good

![initial results](init-260608-notch.png)

> Use as little notch filter bandwidth and attenuation as possible. Noise levels below -50dB are considered good enough. Do not use notch filters to reduce noise below that level as it introduces unwanted signal lag.

So we start below 50 dB except for a couple of spikes, and after filtering we are substantially below. We could probably drop the second set of notches and only do the primary harmonic but maybe not. Anyway our out of the box filter
on first and second harmonic does just fine.

#### Single Notch, Loop rate

Switching to a single notch but increasing to evaluate a loop rate (updating the notch at 400 Hz rather than at 200 Hz or something) is still really nice and hopefully lower latency. It held up with some control twitches - at roughly the same total energy input, but twitching the loiter target back and forth horizontally, and commanding a flat spin. Gemini argues for a vertical climb test to get the RPM up into the 15k range where the primary motor harmonic would overlap with its guess of a 250 Hz and 310 Hz frame resonance (based on the higher motor harmonics being smeared out somewhat below and above their natural rates).

![Vibration from accel](1-notch-vibe.png)

Very low; under 10 was simply "good" with no further comment, versus nuanced descriptions above that.

![Rates](1-notch-rates.png)

No oscillation visible in the rates, you can clearly see my commanded twitches in the second half of the flight.

![RPM](1-notch-rpm.png)

Still a systemic gap between (0, 1) and (2, 3) which I think is just an off-center weight fore and aft.


-----

QuickTune pass one. Strictly reduced a few values from the initials.
Checked in as commit 27edae822d4aea576cf6c345b62af4b5aa400256. Was a pretty
still day but the failure mode from not enough wind is supposed to be too aggressive a tuning not too cautious a one, so I think this is reasonably clean. I suspect what happened is that it tried to increase each one, decided it was a failure, and dropped by the target percentage which ended up slightly below where it started. which I'm fine with.

Note that it didn't really "do" anything, basically just hovered there, whined a little, and moved on with updates in Messages.

----

Autotune cycle 1:

#### Roll

Tests:

* The resulting ATC_ANG_RLL_P parameter value is smaller than 4.5
* The resulting ATC_RAT_RLL_D parameter value is equal to the AUTOTUNE_MIN_D parameter value (AUTOTUNE_MID_D = 0.0005)

Results

* ATC_ANG_RLL_P,18.37906 (up from 4.5)
* ATC_RAT_RLL_D,0.004112592 (up from 0.0031)
* ATC_RAT_RLL_I,0.08487533 (down from 0.101)
* ATC_RAT_RLL_P,0.08487533 (down from 0.101)
* ATC_ACCEL_R_MAX,127035.2 up from 116700

Both Roll checks pass, D is 10x the min value, no reason to disbelieve this.


----

#### Vertical bounce

I refuse to call it a "punchout". Attempted settings:
max v accel to 2.5 m/s2 and max speed at 10 m/s, so it would wind up to full throttle.
Over 12s it climbed from 1m to 78.5m, average speed of 6.45 m/s.
Throttle rose from 0.12 to a peak of 0.35 about halfway through the climb, then I backed out of it then rolled back in to a second peak of 0.31. Last 18m or so of climb were after the throttle was dropping quickly toward idle.

![Vertical bounce graphs](260613-vertical-bounce.png)

Over just that climb period, the motor fundamental frequency rose to peaks of ~154 Hz and then 148 Hz on the second lower spike, from a hover at about 100 Hz. Notch tracks the noise really nicely. The second harmonics are visible but dimmer. It seems like there's more distributed noise until the throttle starts to climb, then it converges on a few sharper lines.

VibeX got up to 15 a few times but no clipping.

Limited to just the climb period where the rising throttle swept the fundamental frequency up 50 Hz, post-filter noise highest peak is -75 dB, oddly for the Y channel in particular. So even during this aggressive climb it was still at quite desirably low levels of noise.

#### Pitch tuning

I completed this but switched modes before landing, which seems to have lost it. I could recover
it from the logs I think, or I'll just re-run in the still air tomorrow morning if it doesn't rain.

Second iteration:

* ATC_ACCEL_P_MAX,138192.4 from 116700
* ATC_ANG_PIT_P,23.45685 from 4.5
* ATC_RAT_PIT_D,0.004828416 up slightly from 0.0035
* ATC_RAT_PIT_I,0.04900767 down from 0.10125
* ATC_RAT_PIT_P,0.04900767 down from 0.10125

This sets off none of their red flags in [the section](https://ardupilot.github.io/MethodicConfigurator/TUNING_GUIDE_ArduCopter.html#952-pitch-axis-autotune). They say the quality of the tune is proportional to the ATC_ANG_RLL_P, ATC_ANG_PIT_P, and ATC_ANG_YAW_P parameters for their respective axis and that's the 23.4, so I won't worry that RAT I and P are less than for roll. This could also just reflect that it's much easier to roll than to pitch, just from the weight distribution.

---

#### Yaw tuning

ATC_ANG_YAW_P is barely over their 4.5 cap but I'm okay with that. other values tightened up.

probably should rerun but not now. I ran YawD for giggles, it also set some values.

#### Retune and overall

It all seems fine? final values aren't the defaults and aren't on the limits for all of them, so nominally it converged. I'm not sure that the "raise X% until oscillation and then drop Y%" doesn't produce a systematic drift if you repeat it, but that's fine.

### VIO bench flights (2026-06-29): two hops with the coordinator `bench` profile; end-of-flight power limit

**Setup:** First flights with the **coordinator** running the **`bench` VIO profile** (**vio-tracker** + **vio-estimator** / `vins_fusion`) alongside the FC. The bench **pose tap** -- presently only a **copy-paste block** in the coordinator `bench-estimator.md`, used here as a **standalone recorder** -- was copied to disk and **piped to a log file**, capturing the VINS **`/tmp/chobits_server`** pose stream (`float[10]`: quat **wxyz** + pos **xyz** + vel **xyz**). By eye the **positions moved and held** plausibly, but as **raw numbers** there was **no way to judge scale or direction** without the FC/GPS trajectory to align against (coordinator issues **#30** recorder, **#31** post-flight pull).

**Flight 1 -- squirrelly, no RTK (confounded recovery):** FC **never connected to the NTRIP server** and **never got an RTK lock**; handling felt **weirdly squirrelly**. Two variables were changed **at once** before it worked: a **full power-cycle including the radio** *and* a **relocation to bare concrete with no metal nearby**. After both, the link **came through** and the next hop flew well. Because both changed together, the fix is **not cleanly attributable**.

**Hypothesis (explicitly uncertain, two likely-separate roots):** The **NTRIP-never-connected** symptom is a **datalink / correction-stream** problem (corrections arrive over the link) -- most plausibly cleared by the **radio power-cycle**. The **squirrelly handling**, in an environment **with metal around**, points to **magnetic interference (compass) and/or GPS multipath** -- compass distortion -> yaw/position error -> erratic hold; multipath -> degraded GNSS -> no RTK -- most plausibly cleared by the **bare-concrete relocation**. The two changes map onto the two symptoms. The `.bin` would disambiguate via **`GPS` `NSats`/`HDop`/`Status`**, **`MAG`** fields + compass innovation, and EKF mag/vel/pos variances (same instruments as the 2026-04-19 entry).

**Flight 2 -- good, then power-limited at the end:** Flew well after the move. At the **end** it **almost settled very gently into the grass**, then **refused to lift more than a few inches even at ~3/4 throttle** -- which in alt-hold is a **climb/height command**, not direct thrust. **Post-flight: motors cool, battery noticeably warm.**

**Hypothesis (explicitly uncertain):** **Battery power limiting at low state-of-charge.** **Warm pack + cool motors** points at **I^2R dissipation in the battery** (high internal resistance / deep discharge under load), not motor heating. The **gentle settle then can't-climb** is consistent with either **raw voltage sag** past the **LiPo knee** (motor outputs saturated, no thrust margin) **or**, more specifically, a **low-voltage battery failsafe** initiating a **controlled descent** that then **thrust-limited** against override. Distinguish in the `.bin`: **`BAT.Volt`** vs **`BAT.Curr`** (sag under current spikes; loaded-vs-resting gap = internal resistance; consumed mAh vs pack capacity), any **`BATT` failsafe event / `MODE` -> LAND** at the settle moment, and **`RCOU`** outputs **pinned high** while **`CTUN`** altitude sags. **Action before next flight:** review **battery-failsafe thresholds**; likely flew into the knee.

**Data state / capture chain:** VINS **pose log** captured for both hops (standalone recorder). **`.bin` not yet pulled** -- manual download pending (`coord flight pull` not built, coordinator **#31**). For calibration: **Flight 2** (good RTK) is the **first usable VINS-vs-GPS sample** once the log is pulled and time-aligned (coarse on GPS-second, refine by motion cross-correlation); **Flight 1** (no RTK) is **"unassessable" for calibration** by the GPS-quality gate -- a diagnostics case, not a ground-truth sample. Pose log + `.bin` are exactly the two inputs the calibration-eval notebook will take.

### Controlled VIO capture: vibration-free baseline vs armed (2026-07-05)

Two matched runs designed as a **control experiment for camera vibration**. The coordinator logged the **raw OAK-D IMU + feature streams** (`vio-ipc-record` on `chobits_imu`/`chobits_features`, estimator stopped so the recorder could bind them; recipe in coordinator [`docs/bench-capture.md`](../../docs/bench-capture.md)). FC on `LOG_DISARMED=1` for both (**revert after**).

- **Run 1 -- disarmed handheld baseline** (`datasets/flights/rekon10/260705-handheld-noarm/`): hand-carried through deliberate cases (near/far scene depth, foliage, static "hover" holds, pure rotation, and **aggressive/barrel-roll** motions not attempted under power), outdoors with a good fix. **EK3 runs while disarmed**, so this is a **vibration-free** trajectory with GPS truth. Coordinator fixture `wave-20260705-112443.bin` (24,714 IMU + 4,937 feature packets).
- **Run 2 -- armed flight, VIO logged** (`datasets/flights/rekon10/260705-vio-logged/`): actual powered flight -- the **vibration treatment** (motors + flight dynamics + the **hard-mounted** OAK-D; the rubber "grommets" turned out to be pads, not male/female decoupling pass-throughs, so no isolation right now). Coordinator fixture `wave-20260705-114708.bin` (30,307 IMU + 6,052 feature packets).

**Design intent:** if VINS agrees with GPS/EKF in the vibration-free run but degrades under power while the notch-filtered **FC** EKF stays good, that convicts **motor vibration on the hard mount**. Also FFT the OAK-D IMU for the motor fundamental/harmonics (known from the notch-tuning runs) to see whether the camera *feels* the motor. Reprocessing plan and paths tracked in coordinator **#42** (replay inputs through the real `vins_fusion`, align on `t_mono` by motion cross-correlation since both FC `.bin`s are **1980-dated** -- no GPS wall-clock at disarmed-log start).

**RTK gotcha (again):** RTK **refused to come up** until the **Boxer was power-cycled**. Earlier theory was Mission Planner beating mavproxy to the connection, but a *radio* power-cycle fixing it points at the **ELRS uplink / backpack stalling the RTCM stream** (base -> ntrip -> mavproxy -> UDP -> boxer-txbp -> ELRS -> FC -> F9P), not GCS contention. Next recurrence: check the mavproxy/backpack RTCM stream is alive before blaming the GCS.

> **Update (2026-07-30):** a read of the backpack firmware source supports the Mission-Planner-contention side and folds both hypotheses into one -- still unconfirmed (no GCS caught red-handed). Consolidated, with the diagnostic to run next time: coordinator [`docs/rtk-corrections-path.md`](../../docs/rtk-corrections-path.md), [coordinator#99](https://github.com/symmatree/coordinator/issues/99).

### First VIO-in-the-loop flight (2026-07-09): woods traverse under `VISO_TYPE=1`, FC logged our vision, `LOG_REPLAY` on

**Setup:** First flight with the **full coordinator flight stack** feeding the FC in the loop -- **vio-tracker** + **vio-estimator** (`vins_fusion`, now **stereo-only `imu:0`**; the runaway IMU-fusion config is off, coordinator [#69]) + the **coordinator-mavlink router** publishing pose to the FC over **`/dev/ttyAMA0` @ 1.5 Mbaud** (MAVLink2). `VISO_TYPE=1` (VisOdom backend live), `LOG_REPLAY=1` + `LOG_DISARMED=1`. Two coordinator bring-up fixes landed today to get here: the FC UART must be the **real node `/dev/ttyAMA0`, not the `/dev/serial0` symlink** (Docker `devices:` won't follow symlinks -> the router crash-looped on ENOENT; coordinator [#76]), and the deployed **`oak_d.yaml` was re-seeded to `imu:0`**.

**Arming:** an earlier pre-arm **"Bad Vision Position"** blocked arming (the expected `VISO_TYPE=1` + unhealthy gate), then on a later attempt it **armed anyway** -- reason not yet established (vision presumably went healthy once the estimator converged / the router delivered a good stream; **check the messages log**).

**Flight:** a real **under-canopy-ish traverse** -- **into the woods ~30-40 m and back out a different way** (a loop, not a retrace) -- plus a **vertical excursion** (climb-rate still high from the straight-up test). Likely **GPS degradation** in the trees and a **possible RTK / NTRIP-corrections loss** out of the Boxer's wifi range (base -> ntrip -> mavproxy -> boxer backpack -> ELRS -> FC; the corrections ride wifi from the ground station). So: a GPS-good -> degraded handoff, in the vision-in-the-loop regime we actually care about.

**What we captured (rich):**
- **FC `.bin`, replay-grade *with vision*:** `LOG_REPLAY=1` + `VISO_TYPE=1` should give the vision we sent (**`VISP`** position / **`VISV`** velocity) **and** the EKF-replay data -- so EKF3 can be re-run offline (ArduPilot `Replay`, matching Copter-4.6.3) on real flight data with our ExtNav in the loop (coordinator [#64]).
- **Coordinator captures:** the in-tracker capture (coordinator [#72]) wrote **~1104 files** -- periodic **disparity PNGs + RGB stills + JSON sidecars** (device-timestamped) -- to `/captures`, and the tracker **stayed up throughout** (capture did not destabilize VIO on real hardware).
- **First live onboard estimator run:** `vins_fusion` producing pose at **~27 ms/solve** on the Pi 4B -- the first time the live onboard estimator has been observed at all (prior VIO analysis was offline replay of recorded input).

**Data state:** `.bin` + `/captures` **not yet pulled** (`coord flight pull` still unbuilt, coordinator [#31]). Decode/analysis pending; the scientific writeups (VINS-vs-GPS, gate behavior across the GPS handoff, whether the woods leg tracks, still-image quality) go to coordinator `analysis/vio-quality-experiments.md` and friends once extracted. **FC clock unset** (logs 1980-dated) -- time-align on GPS-second + motion cross-correlation as before.

**Systems exercised in one hop:** full coordinator flight stack onboard (first light), coordinator-mavlink -> FC serial link, in-tracker disparity+still capture, VISO/ExtNav pre-arm + arming, a real woods traverse + vertical, and a probable GPS/RTK-degradation event.

### Sensor raft material (2026-10-27)

The layout under discussion with flight-analysis: battery on top, a sensor raft (camera modules,
the Blackfly, accelerometers) hung below it on rubber isolators. The raft exists because the whole
stack did not fit on top of the vehicle without separate pods on the arms, which were awkward and
marginal; the cheese plate is a large area to mount things on, and the rubber isolators are the
isolation. The raft today is 9 mm aluminum cheese plate; the question was how well a solid
aluminum sheet with a few drilled holes, or a 3/16" x 3" steel bar from the hardware store,
would resist bending by comparison.

**Decision: stay with the cheese plate**, moving to the 10 mm plates B&H sells. Bending
stiffness goes as `E * t^3`, so thickness wins. A raft bending mode inside the excitation band
(the 153 Hz arm mode and the 262 Hz blade-pass line in [vibration-testing.md](vibration-testing.md))
would amplify what the isolators let through:

| raft | E * t^3 (N m) | areal mass (kg/m^2) |
|---|---|---|
| 10 mm aluminum, solid | 69,000 | 27.0 |
| 9 mm aluminum, solid | 50,000 | 24.3 |
| 9 mm aluminum cheese plate, ~25% stiffness lost to holes | ~37,000 | ~19 |
| 3/16" (4.76 mm) steel | 21,600 | 37.4 |
| 6 mm aluminum, solid | 14,900 | 16.2 |
| 3 mm aluminum, solid | 1,900 | 8.1 |

Steel and aluminum at the *same* thickness are a wash: a plate's natural frequency goes as
`t * sqrt(E / rho)`, and `sqrt(E / rho)` is about 5050 m/s for both. The 3/16" steel bar would put
the raft's first mode at roughly half the frequency of the 9 mm aluminum for the same span, at
about twice the mass (a 3" x 12" piece: ~870 g steel against ~450 g cheese plate). What steel
buys is mass, which lowers the isolator natural frequency for a given set of mounts; softer
mounts do the same at the cost of sway. 9-10 mm aluminum also taps, so brackets bolt straight in;
3/16" steel is through-bolt territory.

**Isolators.** First pass is stacking the rubber isolators on hand to see how soft it can be made.
Two identical isolators in series halve the stiffness (natural frequency down by `1/sqrt(2)` per
doubling, static sag doubled); the stack also lengthens the lever between the mount plane and the
raft, so the rocking modes come down faster than the bounce mode. On the shelf as the next step
if rubber cannot get there: DJI Matrice 400 gimbal dampers (the dual-neck ball type, isolation
from the necks shearing, rated as a set -- "a gimbal up to 3 lb with the dual downward gimbal
connector", count per set not stated). Those need mounts with ears designed for them, so they are
not at the top of the list.

### FC parameters reset to defaults (2026-09-27)

The flight controller's parameter store reset itself to firmware defaults -- frame class, serial
config, `STAT_BOOTCNT`. `SERIAL4_PROTOCOL` went with it, so the FC stopped putting MAVLink on
the coordinator's UART. It was reloaded from `ardupilot/rekon10-methodi.param` and round-tripped,
and that was the end of it.

It happened during a week of **actively rewriting the client that talks to the FC over that
link** -- `coord-fc-log` was being changed and re-run against the vehicle repeatedly. Correlation
only; see below.

Recording it because identifying it took a day. The symptom was `wait_heartbeat` failing with
*"no heartbeat from the FC on /dev/ttyAMA0"*, which reads as a fault in the thing being changed,
and there was no prior instance of this failure mode to recognise. The FC was powered and
behaving normally, the coordinator end was correctly configured, and nothing had changed in
either repo's link configuration.

**What dated it.** `coordinator-mavlink` writes `vehicle.tlog` per boot (#220), so the link's
health was already on disk:

| boot | router up (UTC) | bytes | good MAVLink |
|---|---|---|---|
| `f9de2554` | 09-26 23:31 | 712,543 | 100.0% (18,547 good / 8 BAD_DATA) |
| `97c239ed` | 09-27 12:24 | 53,349 | 99.6% (1,390 / 5) |
| `176422e9` | 09-28 00:37 | 18,957 | 0.1% (1 / 1,075) |
| `c1962575` | 09-29 01:36 | 1,942 | 0.0% (0 / 121) |
| `3edf4e3e` | 09-29 02:42 | 21,810 | 0.1% (1 / 836) |

Healthy sessions carried `AHRS`, `VFR_HUD`, `SYS_STATUS`, `ATTITUDE` and `GLOBAL_POSITION_INT`
at their usual rates; the later ones carried runs of `0x00` and `0xE0`, and a raw read of the
port returned nothing. So the change sat between 09-27 12:24 and 00:37 UTC the next day. The
coordinator end was checked and was not involved -- `serial0 -> ttyAMA0` with `disable-bt` in
force, getty masked, port at 1500000 -- and 1,568 `coord-throttle` samples across four boots
were all `[clean]`.

**Cause was never established.** It correlates with the log-download attempts above, with no
known causal direction. The operator's theory, held without evidence, is an FC crash landing
badly among start/cancel/retry calls arriving in quick succession. A detached UART ground was
found later but probably during disassembly rather than before it. The boots between the reset
and the diagnosis were USB-powered with logging correctly disabled on USB, so no dataflash log
covers the window.

Useful for next time: a total wipe is the expected shape of a storage fault on this board rather
than partial damage. All four `AP_FlashStorage::init()` inconsistency paths discard the whole
store, the H7 header check rejects any partially-programmed 32-byte block, and the `AP_Param`
backup area is compiled out on `TBS_LUCID_H7` because its hwdef defines `STORAGE_FLASH_PAGE`.

**Two failures that looked alike.** `fc-log-50.bin.part` is stamped 09-26 23:54, inside the
`f9de2554` session, so that pull failed against a fully healthy link -- it was the windowed
transfer's own defect, superseded by #408 and #420. The failures from 09-28 on were this.

The compass calibration was the only thing the export could not restore on its own, since no
fragment held it and the device id is written by detection. It returns when the GPS/compass is
reconnected -- the GPS runs on 4V5 so it is powered and therefore discovered over USB as well as
in flight. Pinned in a fragment afterwards (#433).

### PPS board: two pigtail legs not passing the signal (2026-10)

All five pigtail legs now pass the signal. Two did not at first (U2 channels 3 and 4,
pins 8-13, the NE and NW legs in the design). The adapters were excluded by swapping them between
legs, then the legs measured good -- grounds solid, 1k from each signal pin to its `Y` -- which left
the input side: the jumper feeding `3A`/`4A` (pins 9 and 12, the `T2_FRONT` net) was free-floating,
so those two inputs were never driven. Reconnected 2026-10.

### FC reboot loop on every power-up, cleared by a reflash (2026-10-27)

Two days after the 2026-10-25 soft-mount check flight the FC would not stay up: on battery and
on USB alike it booted far enough to drive the SH1106 and show the no-GPS / pre-arm text, then
reset, on a 3-4 s cycle. Mission Planner could not hold a connection long enough to flash it.
Its "Force Bootloader" is a MAVLink reboot-to-bootloader command and needs the application
alive to answer; the unplug-and-replug route races the ArduPilot bootloader's handoff to the
application and lost every time.

**What the card held.** `LOG_DISARMED=2` means every battery boot wrote a log, so the card had
logs 65-69 plus a `crash_dump.bin`. They are kept at
`datasets/flights/rekon10/bench-20261027-crashing/`. Each log stops at the same instant:
1.736-1.738 s after boot in 65, 67 and 68, and past 3.96 s in 66, which was the boot that copied
the dump to the card and ran a gyro calibration before its main loop started. Measured from the
end of init (the `Relay4 LOW` event) both are about 0.66 s. With the watchdog on
(`BRD_OPTIONS=1`) the cycle is: hard fault, watchdog reset two seconds later, bootloader,
application, repeat.

**What the dump held.** It is CrashCatcher format. The register block is intact; the memory
part is not -- the first region header reads `0x00000000-0x30003400` and about 190 bytes of
data follow before the flash region's erased `0xFF`, so there is no backtrace and no fault
status register, and `CrashDebug` rejects the file. The registers say: HardFault (exception 3),
in the main thread (process stack pointer inside `__main_thread_stack`), program counter
`0x08081a3a`, which the published 4.7.2 ELF (`firmware.ardupilot.org/Copter/stable-4.7.2/
TBS_LUCID_H7/arducopter.elf`) resolves to `NavEKF3_core::CovariancePrediction` + 0x44a5.
The function had been entered normally: r5 holds `NavEKF_core_common::KHP`, which the
function loads from its own literal pool, r0, r1, r3, r10, r11, r12 and lr all point inside
`KHP`, and `this` is `0x200055c0`, a DTCM heap address with no symbol.

**That code has no business running at 1.7 s.** EKF3 cores are allocated one second after the
AHRS first runs and bootstrapped only once `setup_core` can get the GPS lag; in both 10-25 logs
that is "EKF3 waiting for GPS config data" at 10.0 s and "EKF3 IMU0 initialised" at 15.4 s and
16.6 s. The predictor's callers are `UpdateFilter`, `CovarianceInit` (bootstrap) and
`resetQuatStateYawOnly`, all core code. So control was diverted into a function whose object
did not exist, at the same moment on every boot.

**What was the same as the good flights.** Firmware: `ArduCopter V4.7.2 (fb773567)` in the
10-25 logs and in the crashing ones. Parameters: identical apart from auto-learned values
(gyro offsets and cal temperatures, `BARO1_GND_PRESS`, `MOT_THST_HOVER` 0.35 to 0.19, the
`STAT_*` counters). `STAT_BOOTCNT` went 74 to 117 with one 242 s flight between. MCU 3.28 V and
38-44 C; IMU, baro and mag healthy to the last record. Boot type does not matter: 66 was a
normal boot (gyro calibration ran and the offsets changed) and 67-69 were watchdog boots
(calibration is skipped after a watchdog reset; the values carried over unchanged), and all of
them died at the same place.

**Resolution.** Reflashed with the published 4.7.2 `arducopter_with_bl.hex`. That image is one
contiguous segment `0x08000000-0x0819B59C`; parameter storage is flash page 14, outside it,
and the parameters survived. The board flew the same day. The same image written over the same
image, with no parameter change, cleared it, so the working theory is that the flash contents
had changed. Cause not established. Two earlier flash-shaped events on this chip: the
2026-09-27 parameter wipe above, and the flash error the FC reported at every startup that the
4.7.0 to 4.7.2 upgrade on 2026-10-24 was the fix for
([`ardupilot/ardupilot-4.7.2-sys/`](https://github.com/symmatree/coordinator/tree/852c8d8/ardupilot/ardupilot-4.7.2-sys)
is the `@SYS` export taken right after that upgrade).

**For next time.**

- The `WDG:` status text that carries the fault type, address and scheduler task goes out
  before the logger opens, so it is not in the `.bin`. `mavproxy.py --master=<port>` prints
  it the moment the port opens; Mission Planner's connect sequence is too slow to catch a
  1.7 s boot.
- The crash dump is written only if its flash region is blank, so one dump file does not mean
  one crash, and later crashes in a loop leave nothing new.
- With a `crash_dump.bin` on the card, 4.5.1 and later refuse to arm until it is deleted.
- Below the application there is the STM32 ROM DFU: hold the bootloader button while plugging
  in USB and the board enumerates as `STM32 BOOTLOADER` (0483:DF11). Mission Planner's "Load
  custom firmware" offers DFU for a `.hex`; the one attempt here failed on the first DFU
  control request before any erase. `dfu-util` takes a raw image at an address, and a
  converted copy of the 4.7.2 image with its SHA256 is in the dataset folder under `flash/`:

  ```
  dfu-util -d 0483:df11 -a 0 -s 0x08000000:leave -D arducopter_with_bl-4.7.2-TBS_LUCID_H7.bin
  ```

### Replacement ESC, and MR30 connectors on the motor leads (2026-11-21)

**Why the ESC came out.** After the 2026-11-07 crash, a motor test with four new motors had NW
running jumpy and lumpy while the other three ran smoothly. A spare motor on the NW connector
did the same, so the fault was between that connector and the ESC: the leads and pads, or that
ESC channel (2026-11-16; the crash record is
`datasets/flights/rekon10/2026-11-07-crash/README.md`). The ESC was replaced with the spare,
an identical TBS Lucid 60A 4-in-1, flashed with **stock AM32 v2.22** rather than the
calibrated v2.20 build in `firmware/esc/`, whose only change was the voltage and current
telemetry constants.

**Motor leads now use MR30s**, the three-pin connector, in place of the stacked XT30 pairs
(two phases on one XT30, the third on a second XT30 with its black contact removed). The MR30s
are soldered to the new ESC's motor pads, male on the ESC side.

**Bench check, motor test in Mission Planner:** all four channels ran a trial motor on an MR30
pigtail correctly. The test letters came out as `ardupilot.md`, "Which motor is which", has
them: A = NE, B = SE, C = SW, D = NW.

### FC breakout daughterboards, and the backup FC goes in (2026-11-23)

**The backup FC goes in**, not because anything was suspected on the first one, but to do the
wiring fresh through daughterboards.

**Two protoboard daughterboards beside the FC.** Power and ground daisy-chain along them and
the signals pass through, so the pigtails to the rest of the vehicle originate there. The FC
connects to them by short whips of very flexible wire. Every time the stack came apart before,
signal wires that had worked back and forth snapped and needed small patch jobs; more silicone
gave some relief. The PCB this becomes, and what it is for: [fc-breakout.md](fc-breakout.md).

**Whether it cuts breakage** depends on what caused it before. Breakage from moving things on
the far side, such as relocated radios, the daughterboards make harmless. Breakage from moving
the FC itself, or from hitting unrelated wires while doing something else, the whips are no
better protected against than the old pigtails were, though they are better, softer and more
flexible wire.

**The first FC, for the record.** Firmware: Copter 4.7.2 (`fb773567`), `https://firmware.ardupilot.org/Copter/stable-4.7.2/TBS_LUCID_H7/arducopter_with_bl.hex`. Loaded 2026-10-24 as the fix for the FC reporting a flash error at every startup; [`ardupilot/ardupilot-4.7.2-sys/`](https://github.com/symmatree/coordinator/tree/852c8d8/ardupilot/ardupilot-4.7.2-sys) is the `@SYS` export taken right after. Reflashed with the same image on 2026-10-27 after the reboot loop ([build log](flight-platform-build-log.md#fc-reboot-loop-on-every-power-up-cleared-by-a-reflash-2026-10-27)). History: 4.6.3 to 4.7.0 on 2026-07-27, 4.7.0 to 4.7.2 on 2026-10-24.

Its pigtails, as wired:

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

**The I2C buses are rewired as two** (in place by 2026-11-28; [fc-breakout.md](fc-breakout.md),
*I2C split*), largely to address the compass not reading on USB power, after earlier partial
attempts had not worked.

**The first ESC's firmware.** It self-reported as F421, EEPROM v2, TBS_6S_4IN1_F421, version 2.16. Flashed v2.20
using the web configurator, pushed default config: EEPROM v3.

**Its calibrated current/voltage telemetry (custom build).** Stock `TBS_6S_4IN1_F421` leaves the
current/voltage constants on generic fallbacks that read badly here (voltage ~1.44x low; a
~80 A/ESC zero-throttle current phantom). Fixed with a 3-constant patch to `Inc/targets.h` built
from the v2.20 tag -- `TARGET_VOLTAGE_DIVIDER 158`, `CURRENT_OFFSET 1600`, `MILLIVOLT_PER_AMP 20`
(scale still generic) -- flashed to all 4 ESCs via ArduPilot passthrough (`SERVO_BLH_AUTO=1`).
Reproducible build env, patch, and hex: [`firmware/esc/` (coordinator)](../../firmware/esc/README.md). Full
derivation in [coordinator#117](https://github.com/symmatree/coordinator/issues/117).

**The first FC and the first ESC, now out of the vehicle, carry an unresolved current-sense
fault.** Together, the FC's current input (PC1, `BATT_CURR_PIN` 11) read a fixed ~9.9 V, above
the ADC's ~3.6 V range, so it reported a constant false current; which board is at fault, the
FC's input or the ESC's current-sense output feeding it, is not known. On that FC, `Cur2` (PA7)
measured a stable 0.667 MOhm to GND while PC1 climbed.

### SERIAL7 receive leg open on the breakout (2026-11-28)

Over the mLRS link, telemetry and STATUSTEXT reached the ground but nothing went the other way:
Mission Planner's parameter download received no parameters, the accel calibration never
prompted, and GPS corrections were not accepted. After disassembly and probing, the radio side
was fine; the FC side lost continuity on that one pin, the FC's receive line for SERIAL7,
somewhere between the pad and the pigtail. Repaired 2026-11-29; the link works both ways.

### IMU and compass recalibrated, check flight, roll and pitch autotune (2026-11-29)

IMU and compass recalibrated, then a check flight: a hover, then AutoTune on roll and pitch
(SC, `AUTOTUNE_AXES` 3). The motors are now slightly soft mounted; with the new motors, the
replacement ESC and the former backup FC, this is the first tune on the rebuilt airframe. The saved
gains are coordinator#782; `ardupilot/inputs/tuning.param` carries them.

### Reassembled (2026-11-30)

All up, with battery and all wiring, 3014 g ([masses.md](masses.md)), the first all-up weight.
The lower module is at capacity: the area between the landing gear is basically solid with
electronics and wiring.

### First custom PCBs ordered (2026-12-13)

The build moves from protoboard to custom boards, whether or not this spin works first time.

**Boards, from OSHPark:** chosen because tariffs would have increased the cost massively, and
there is no rush.
- **Campod header board:** six, sent to the fab. OSHPark sells in threes. It is Seth's layout
  (coordinator#929) of the board in [campod.md, *Header board*](../campod.md#header-board).
- **Coordinator HAT:** awaiting panelization, expected on Monday 2026-12-14. Seth laid out the
  slimmed board, [coordinator-hat.md](coordinator-hat.md), in coordinator#935.

**Parts:** a single Mouser order, in Warehouse Processing on 2026-12-13. It covers the three
boards' `bom-mouser.csv` files under `docs/rekon10/` and an ESP32-P4-DevKit for a campod test.
The FC breakout's parts are in that order, but its board has no layout yet.

**On the way to these boards:**
- The power and PPS legs went from Molex Micro-Fit to JST XA, for size and cost. Every cable
  except the GH accelerometer pigtails now crimps the same SXA contact.
- The HAT was cut back to seven legs, two 5 V aux outputs and two buffers, so that layout was not
  blocked on carrying everything it might need.

**For a second spin:** what is already known goes in coordinator#940 (campod header) and
coordinator#941 (HAT).
