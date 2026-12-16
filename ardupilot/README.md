# ArduPilot FC configuration -- rekon10

Flight-controller configuration for the **rekon10** airframe, concentrated in the
coordinator repo alongside the code that supports it. Board **TBS_LUCID_H7**,
firmware **ArduCopter 4.7.3**.

The fragments in `inputs/` are the source we maintain: small per-subsystem files we edit
and **apply to the FC**. `rekon10-methodi.param` is the last full dump off the FC -- the
ground truth `verify.py` checks the fragments against. Hardware/build narrative lives in
[`docs/rekon10/`](../docs/rekon10/README.md) (especially [`ardupilot.md`](../docs/rekon10/ardupilot.md)).

## Layout

| Path | What it is |
|------|------------|
| `rekon10-methodi.param` | **Ground truth** -- the last full parameter dump exported from the FC (Mission Planner *Write Params* -> *Save to File*). Do not hand-edit; replace wholesale with a fresh export. |
| `inputs/*.param` | **The maintained config** -- one commented `.param` per device/subsystem, named for what it holds, applied to the FC. Inspired by the ArduPilot Methodic Configurator. |
| `ardupilot-sys/` | The FC's `@SYS` files (threads, UARTs, DMA, timers, flash and storage images), captured right after the current firmware was flashed. |
| `verify.py` | Round-trip check: every fragment value matches the export (see [Verifying](#verifying)). |
| `gen_defaults_sitl.py` | Dumps a firmware version's code-defaults from SITL -- used on a firmware bump to tell "the default changed" from "our value changed." |
| `*.waypoints` | Missions, QGC WPL 110 as Mission Planner saves them. Loaded with `coord fc-mission push` (see [Loading a mission](#loading-a-mission)). The file format, what each command does in Copter, and what has been checked in SITL: [missions.md](missions.md). |
| `rotation_mission.py` | Writes `stepped-rotation.waypoints`: a full turn in place in fixed yaw steps, holding after each (see [missions.md](missions.md)). |
| `scripts/*.lua` | Lua that runs on the FC. Deployed by copying to `APM/scripts/` on the FC's SD card (`SCR_ENABLE` is 1); the firmware loads the directory at boot. `pps-feedback-arm.lua` arms the PPS feedback pin each boot -- see `docs/rekon10/ardupilot.md`, "Camera feedback pin". `payload-collect.lua` relays starts and stops of collection -- the mission's markers (`DO_SEND_SCRIPT_MESSAGE`, id 1) and `COMMAND_LONG` `MAV_CMD_USER_1` from any channel -- as `NAMED_VALUE_FLOAT` "collect" for the payload (coordinator#970); it needs ArduPilot's Lua MAVLink modules beside it, `scripts/modules/MAVLink/` copied from Copter-4.7.3, deployed to `APM/scripts/modules/MAVLink/`. |

The fragments are hand-curated: they carry the rationale and provenance behind the
build, which is the point. Grouping is by device, so things that interact sit together:
the F9P Rover Lite's serial, GNSS, and onboard compass in `gps-compass`; the Walksnail's
link, OSD, and power relay in `vtx-osd`.

Anything the FC **produces and rewrites on its own** -- learned hover throttle, barometer
ground pressure, auto-detected device IDs, boot/flight counters -- stays only in the
ground-truth export, never pinned here. Pinning a value the firmware overwrites on its own
schedule just makes `verify.py` wrong on a timer.

**A calibration is not in that category and is pinned like anything else.** It is a
measurement of *this* airframe, which is what the fragments are for -- most of what they
hold is specific to this build. The one part of a cal that stays out is the **device id**,
because it identifies the physical part as detected on a given boot and reads 0 whenever
that part is off the bus; see the note in `inputs/gps-compass.param`. Deliberate tuning
(e.g. autotune results) *is* pinned.

## Verifying

`verify.py` is a round-trip check: every value in `inputs/` must match the value in the
export. The fragments are what we apply to the FC; the export is what came back off it, so
a mismatch means a fragment edit wasn't applied, or the FC drifted from the fragments.

It runs in CI (`.github/workflows/ardupilot-verify.yaml`) but only reports -- it is
**not** a required/blocking check. A config change is a PR that edits a fragment, which
you then apply to the FC and re-export; the fragment legitimately sits ahead of the
export (red) between merge and apply, so blocking on green would be backwards. Red just
means "not yet applied." Run it by hand while reconciling: `python3 ardupilot/verify.py`.

## Changing a parameter

1. Edit the value in the matching fragment, with a one-line rationale and
   `provenance: <sha> <date>`. A setting is a pinned line or absent: its comment says what
   the value does now and why, and never mentions, suggests or hedges another setting.
2. Apply that fragment to the FC, re-export, and replace `rekon10-methodi.param` (LF). Either
   Mission Planner / Methodic Configurator (load, then Save to File), or from the coordinator
   with its stack stopped, which does both and writes the export in Mission Planner's format:
   `tar -C ardupilot/inputs -c . | ssh pi@coordinator 'sudo coord fc-params push' > ardupilot/rekon10-methodi.param`
3. `python3 ardupilot/verify.py` -- a mismatch means the fragment and the FC still disagree.

## Loading a mission

From the coordinator with its stack stopped, by the MAVLink mission protocol. The FC's copy
comes back on stdout in the same format:

    ssh pi@coordinator 'sudo coord fc-mission push' < ardupilot/map-test-1.waypoints > readback.waypoints
    diff ardupilot/map-test-1.waypoints readback.waypoints

Item 0 is home, which the FC answers with its own, so that line differs. Every other item
is compared by the tool, and any difference is a JSON line on stderr and exit 1.

On a firmware bump, diff the new export against the old to find new/changed/renamed params
and fold the keepers into the fragments; `gen_defaults_sitl.py` dumps the new version's
code-defaults so you can separate a changed default from a changed value.
