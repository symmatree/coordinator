# Flight hardware: where things are

An index of the hardware material for the vehicle across coordinator, facts and fables, and
the NAS. Each line says what a place answers, so you know when to open it; the content is in
the place itself. The flight-hardware session keeps this current: a new doc, a moved one,
or a place found to answer a hardware question gets a line here in the same PR.

## coordinator

- **`docs/rekon10/README.md`** -- the per-component docs (FC pads, breakout, hub board, HAT,
  campods, FLIR, props, masses, mounts, LEDs) as a question-keyed table. Start there for any
  "what is on this pin / board" question; this index does not repeat it.
- **`docs/campod.md`** -- the campods: what they are, their mounts, wiring and accelerometer
  harness, thermal, the PPS leg. `docs/blackfly.md` -- the FLIR pod on the Radxa.
- **`docs/rekon10/pps-board/`** -- the generator for the PPS board's netlist, layout and
  drawing; `README.md` there says what is generated and what is not.
- **`docs/rekon10/pcb-generators/`** -- the netlist modules and scripts that write the KiCad
  projects in `coordinator-hat/`, `campod-header/` and `fc-breakout/`. Each project directory has its Mouser
  order as `bom-mouser.csv`.
- **`docs/pod-bus.md`, `docs/time-base.md`, `docs/rtk-corrections-path.md`** -- what software
  does with the bus, the PPS and the corrections link. Read when a hardware change moves a
  signal they consume; their content belongs to other roles.
- **`ardupilot/README.md` and `ardupilot/inputs/*.param`** -- the FC configuration as
  fragments with rationale, and how a change is applied. `rekon10-methodi.param` is the last
  export off the FC.
- **`analysis/motors.py`** -- the motor-corner table; every motor label comes from it.
- **`firmware/esc/`** -- the AM32 build for the ESC and its calibration patch (constants in
  `Inc/targets.h`). **`firmware/backpack/`** -- the ELRS backpack build.
- **`docs/handoffs/`** -- the other roles' handoffs, for where their boundary with this one
  sits.

## NAS (`~/datasets`)

- **`flights/rekon10/<flight>/README.md`** -- the per-flight record. The 2026-11-07 crash
  record is `flights/rekon10/2026-11-07-crash/README.md`.

## facts (private: `github.com/symmatree/facts`)

- **`Inventory/things-index.md`** -- tools and parts on hand, with locations;
  `Inventory/categories/electronic-components-and-parts-stock.md` for loose ICs, connectors
  and adapter boards by count. Check before proposing a part order. Items include the
  FT232H, the rangefinder's SUR jumper, header and PA0101 adapters, the AHC/AHCT buffers,
  the DS3234 breakouts, the PicoScope and the DC clamp meter.
- **`topics/power-unstable-pi.md`** -- the power-loss design pattern for the vehicle's Pis.
- **`3DPrinting/monoprice-cadet-printing-workflow.md`** -- printing mounts and parts; build
  volume. **`Devices/Revopoint Range.md`** -- the 3D scanner.
- **`geospatial/locations/base_station.md`** -- the RTK base antenna in the attic.

## fables (public: `github.com/symmatree/fables`)

- **`Drones/rekon10/attachments/`** -- vendor manuals and datasheets: TBS Lucid, Helion
  motors, DS3234, OAK-D, Boxer, Walksnail, GPS pinouts, anti-spark module, BEC, frame.
- **`picoscope/`** -- PicoScope 2000-series manuals and probe guide.
- **`u-blox/`** -- F9P/F9R module notes, the integration manual, UBX messages.
- **`kb/oak-d/oak-d.md`** -- the first-generation OAK-D's specs.
- **`kb/rekon-rx.md`** -- the ELRS receiver's network identity.
- **`kb/drone-configs.md`** -- the pre-build design for the airframe; the as-built docs in
  coordinator replace it.
- **`Drones/flywoo-firefly16/`** -- the small quad, on the same radio.

## Upstream source

- **`~/ardupilot`** -- ArduPilot at 4.7.0 (the vehicle runs 4.7.2). Driver behaviour,
  parameter defaults and hwdefs (`libraries/AP_HAL_ChibiOS/hwdef/TBS_LUCID_H7/`) come from
  here, not from the wiki.
- **`github.com/OLIMEX/ESP32-P4-DevKit`** (cloned at `~/roles/flight-hardware/ESP32-P4-DevKit`)
  -- the P4 pod board's KiCad files per revision under `HARDWARE/`, its BOM, and the demos.
  Pin and power questions come from the schematic (`kicad-cli sch export netlist`), not the
  user manual.
