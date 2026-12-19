# ArduPilot missions on rekon10

How a mission file is laid out, what the commands this repo uses do in ArduCopter, and what has
been checked in SITL. Sources are marked: **[doc]** is the ArduPilot Copter documentation
([mission command list](https://ardupilot.org/copter/docs/mission-command-list.html),
[Auto mode](https://ardupilot.org/copter/docs/auto-mode.html)), quoted where the wording
matters; **[SITL]** is what `harness/sitl_mission/fly_mission.py` showed, with the build. Loading a
mission onto the FC is in [README.md](README.md#loading-a-mission).

## The file

QGC WPL 110, as Mission Planner saves it: a `QGC WPL 110` line, then one tab-separated line per
item:

| field | meaning |
|---|---|
| 1 | sequence number, from 0 |
| 2 | current item (1 only on line 0) |
| 3 | frame: 0 absolute for home; 3 `MAV_FRAME_GLOBAL_RELATIVE_ALT` (altitude above home) for this repo's items |
| 4 | command number (`MAV_CMD_*`) |
| 5-8 | param1-param4 |
| 9, 10, 11 | latitude, longitude, altitude |
| 12 | autocontinue (1) |

Item 0 is home. The FC answers an upload with its own home, so line 0 reads back differently.

## How Copter runs a mission

- **One navigation and one "do" command at a time.** [doc] "During a mission at most one
  "Navigation" command and one "Do" command can be running at one time. The "Do" commands are run
  in order, starting as soon as the navigation command before them completes, and continue while
  the following navigation command executes."
- **So a do or condition command acts during the navigation item after it.** [SITL] A
  `CONDITION_YAW` placed between two `NAV_LOITER_TIME` items turns the vehicle during the second
  loiter; MISSION_CURRENT never reports the `CONDITION_YAW` item itself.
- **The end.** [doc] "Without a final RTL or LAND command the copter will simply stop at the final
  waypoint and the pilot will need to retake control with the transmitter." [SITL] It hovers there,
  holding position and heading.

## Commands this repo uses

**`NAV_WAYPOINT` (16).** Fly to lat, lon, alt. [doc] Delay "the amount of time to wait (in whole
seconds) at the waypoint"; lat and lon both 0 use the current location; alt 0 holds the current
altitude; the heading follows `WP_YAW_BEHAVIOR` (the FC has 2, face the next waypoint) and the
item's own yaw field is not supported -- "to set a specific heading use a CONDITION_YAW command".

**`NAV_LOITER_TIME` (19).** Fly to a location and wait. param1 is the time. [doc] "If left as zero
it will hold at the current location" (lat, lon) and "at the current altitude" (alt). [doc] does not
say whether the time is whole seconds or when the timer starts; the source does (ArduPilot 4.7.3,
the FC's version):
- **Whole seconds.** `AP_Mission.cpp` stores param1 in `cmd.p1`, a `uint16_t`. [SITL] 5.5 flew
  exactly as 5.
- **The timer starts on arrival at the position, not the heading.** `ModeAuto::verify_loiter_time`
  (`ArduCopter/mode_auto.cpp`) starts it once `wp_nav->reached_wp_destination()`, so at the current
  location it starts at once and a turn made during the loiter counts against its time. [SITL] With
  a 10 deg turn at 10 deg/s, a 5 s loiter was 1.39 s turning and 3.71 s still; a 6 s loiter,
  1.39 s and 4.73 s.
- [SITL] At the current location (lat, lon, alt 0) the vehicle held within 0.04 m and 0.3 m of
  height, and `WP_YAW_BEHAVIOR` 2 did not move the heading a `CONDITION_YAW` had set.
- **Write param3 as 1, so the item round-trips.** The FC keeps param3 only as a direction flag
  (`loiter_ccw = param3 < 0`) and reports it back as -1 or 1 (`AP_Mission.cpp`, 4.7.3). A 0 loads
  as clockwise and reads back as 1, so `coord fc-mission push` reports every such item as a
  mismatch, and the push exits 1 although the FC holds what was meant: 37 complaints loading
  `stepped-rotation.waypoints` on 2026-12-12. Copter reads the flag only for circle loiters
  (`NAV_LOITER_TURNS`, `mode_auto.cpp`), not for this hold.

**`CONDITION_YAW` (115).** [doc] param1 the heading (absolute, 0 = North) or the change in heading
(relative); param2 "the rotation speed (in deg/sec) ... 0 uses the default rate, ATC_RATE_WPY_MAX,
which is also the maximum allowed" (the FC has 60; `ATC_RATE_Y_MAX` 0, no further limit); param3
1 clockwise, -1 counter-clockwise; param4 0 absolute, 1 relative. "The new heading is only held
until the next waypoint begins, after which the vehicle returns to the yaw behavior set by
WP_YAW_BEHAVIOR." [SITL] 36 relative 10 deg steps landed 9.9-10.2 deg apart, 360.1 deg in all.

**`DO_CHANGE_SPEED` (178).** [doc] Type "0 or 1: horizontal speed, 2: climb speed, 3: descent
speed"; Speed in m/s; "takes effect immediately and remains in effect for the rest of the mission".
The map-test missions use type 0, 3 m/s.

**`NAV_RETURN_TO_LAUNCH` (20).** [doc] No parameters; climbs to at least `RTL_ALT_M`, returns home,
lands and disarms.

**`DO_SEND_SCRIPT_MESSAGE` (217): the collect markers.** The campods capture only between these
(coordinator#970): param1 1 is `scripts/payload-collect.lua`'s id, param2 1 starts collection and 0
ends it. AP_Mission hands the item to that script, which sends `NAMED_VALUE_FLOAT` "collect" to the
coordinator. A DO item runs when the NAV item after it starts, so an on marker between a leg's start
waypoint and its end waypoint fires as the leg begins, and an off marker after the end waypoint fires
as the leg ends. The script only relays: a mission left mid-leg sends no stop, and capture stays on
until a stop comes from the mission or the coordinator (`coord collect stop`). A mission with no
markers captures nothing.

## Missions here

| file | what |
|---|---|
| `map-test.waypoints`, `map-test-1.waypoints`, `map-test-2.waypoints` | survey lines over the yard at 30-40 m, 3 m/s, ending in RTL. Collect markers around each survey leg: not the positioning run before the first, the caps between them or the RTL. |
| `stepped-rotation.waypoints` | a full turn in place in 10 deg steps for camera calibration over the walkway: hold 6 s, then 36 times turn 10 deg clockwise at 10 deg/s and hold 6 s (about 4.7 s still after each turn); 217 s in SITL. Runs wherever Auto is entered (every item uses the current position and height) and ends hovering for the pilot. Collect on before the first hold, and left on for what the pilot flies next (a calibration flight's box, `mapping/calibration-flight.md`); it ends with `coord collect stop` or another mission's off marker. Made by `rotation_mission.py`. |

## Checking a mission in SITL

    python3 harness/sitl_mission/fly_mission.py ardupilot/stepped-rotation.waypoints /tmp/run

Stock Copter SITL with `WP_YAW_BEHAVIOR`, `ATC_RATE_WPY_MAX` and `ATC_RATE_Y_MAX` set to the FC
export's values; Guided takeoff to 12 m, then Auto; per item, how long it was current, the heading
at its start and end, the time turning and still, and the drift. Calm air and ideal sensors: it
checks what the commands do, not how the vehicle flies them in wind.

**Build.** SITL is `~/ardupilot/build/sitl/bin/arducopter`, built from that checkout at the FC's
own commit: it reports **ArduCopter V4.7.3 (d9c5097c)**, as the FC does. To rebuild it there:
`git checkout Copter-4.7.3 && git submodule update --init --recursive`, then `./waf configure
--board sitl && ./waf copter` with `empy==3.3.4` importable (waf stops without that version). The
[SITL] results above were first taken on V4.7.0-beta7; on 4.7.3 (2026-12-12) the stepped rotation
flew the same: each loiter after a turn current 6.0 s, 1.39 s turning and 4.73 s still (median;
min 4.69), steps 9.5-10.2 deg, 359.7 deg in all, drift under 0.02 m.
