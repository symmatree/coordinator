"""A stepped yaw rotation in place, as a Mission Planner mission (QGC WPL 110).

The vehicle holds its position and height for `--hold-s`, then repeatedly turns `--step-deg`
clockwise at `--yaw-rate` deg/s and holds again, until it has turned a full circle; at the end it
stops and hovers for the pilot. It turns collection on and leaves it on. Every item takes its position and height as "current" (lat, lon and
alt 0), so the mission runs wherever Auto is entered. How the items behave: `missions.md`. The file
is written by `coord fc-mission`'s own writer, so it is in the format that tool reads back.

usage: python3 ardupilot/rotation_mission.py [--step-deg 10] [--hold-s 6] [--yaw-rate 10] > out.waypoints
"""

import argparse
import sys
from importlib.machinery import SourceFileLoader
from pathlib import Path

sys.dont_write_bytecode = True  # loading the CLI would leave a __pycache__ in device-sw/cli, the install set

NAV_WAYPOINT = 16
NAV_LOITER_TIME = 19
CONDITION_YAW = 115
# coordinator#970: the campods capture between these markers (ardupilot/scripts/payload-collect.lua):
# param1 1 is that script's id, param2 1 starts collection and 0 ends it.
DO_SEND_SCRIPT_MESSAGE = 217
COLLECT_SCRIPT_ID = 1
FRAME_GLOBAL_RELATIVE_ALT = 3  # as the repo's other missions

fc_mission = SourceFileLoader("coord_fc_mission", str(Path(__file__).resolve().parents[1] / "device-sw" / "cli" / "coord-fc-mission")).load_module()


def mission(step_deg: float, hold_s: int, yaw_rate: float) -> str:
    n = round(360 / step_deg)
    assert abs(n * step_deg - 360) < 1e-6, f"{step_deg} deg does not divide a full circle"
    items = []

    def item(cmd: int, p1: float = 0, p2: float = 0, p3: float = 0, p4: float = 0, frame: int = FRAME_GLOBAL_RELATIVE_ALT) -> None:
        items.append({"seq": len(items), "current": int(not items), "frame": frame if items else 0, "command": cmd,
                      "param1": p1, "param2": p2, "param3": p3, "param4": p4, "x": 0, "y": 0, "z": 0.0, "autocontinue": 1})

    item(NAV_WAYPOINT)  # home; the FC answers with its own
    # A CONDITION_YAW runs during the NAV item after it, and that item's timer includes the turn.
    # param3 1: the FC keeps a loiter's param3 only as its direction and reads a 0 back as 1, so 1
    # is what round-trips through `coord fc-mission push` (missions.md, NAV_LOITER_TIME).
    # Collection goes on before the first hold and is left on: the stills of whatever the pilot flies
    # next (a calibration flight's box) are kept too. It ends with a stop from another mission or the
    # coordinator (`coord collect stop`), as for any mission left with collection on (missions.md).
    item(DO_SEND_SCRIPT_MESSAGE, COLLECT_SCRIPT_ID, 1)
    item(NAV_LOITER_TIME, hold_s, 0, 1)
    for _ in range(n):
        item(CONDITION_YAW, step_deg, yaw_rate, 1, 1)  # relative, clockwise
        item(NAV_LOITER_TIME, hold_s, 0, 1)
    return fc_mission.write_waypoints(items)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--step-deg", type=float, default=10.0)
    ap.add_argument("--hold-s", type=int, default=6, help="whole seconds: the FC stores it as an integer")
    ap.add_argument("--yaw-rate", type=float, default=10.0, help="deg/s for each turn")
    a = ap.parse_args()
    print(mission(a.step_deg, a.hold_s, a.yaw_rate), end="")


if __name__ == "__main__":
    main()
