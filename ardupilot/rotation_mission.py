"""A stepped yaw rotation in place, as a Mission Planner mission (QGC WPL 110).

The vehicle holds its position and height for `--hold-s`, then repeatedly turns `--step-deg`
clockwise at `--yaw-rate` deg/s and holds again, until it has turned a full circle; at the end it
stops and hovers for the pilot. Every item takes its position and height as "current" (lat, lon and
alt 0), so the mission runs wherever Auto is entered. How the items behave, and what SITL showed:
`missions.md`.

usage: python3 ardupilot/rotation_mission.py [--step-deg 10] [--hold-s 6] [--yaw-rate 10] > out.waypoints
"""

import argparse

NAV_LOITER_TIME = 19
CONDITION_YAW = 115
FRAME_GLOBAL_RELATIVE_ALT = 3  # as the repo's other missions


def mission(step_deg: float, hold_s: int, yaw_rate: float) -> str:
    n = round(360 / step_deg)
    assert abs(n * step_deg - 360) < 1e-6, f"{step_deg} deg does not divide a full circle"
    lines = ["QGC WPL 110", "0\t1\t0\t16\t0\t0\t0\t0\t0\t0\t0\t1"]  # home; the FC answers with its own

    def item(cmd: int, p1: float = 0, p2: float = 0, p3: float = 0, p4: float = 0) -> None:
        lines.append(f"{len(lines) - 1}\t0\t{FRAME_GLOBAL_RELATIVE_ALT}\t{cmd}\t{p1:.8f}\t{p2:.8f}\t{p3:.8f}\t{p4:.8f}"
                     "\t0.00000000\t0.00000000\t0.000000\t1")

    # A CONDITION_YAW runs during the NAV item after it, and that item's timer includes the turn.
    item(NAV_LOITER_TIME, hold_s)
    for _ in range(n):
        item(CONDITION_YAW, step_deg, yaw_rate, 1, 1)  # relative, clockwise
        item(NAV_LOITER_TIME, hold_s)
    return "\n".join(lines) + "\n"


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--step-deg", type=float, default=10.0)
    ap.add_argument("--hold-s", type=int, default=6, help="whole seconds: the FC stores it as an integer")
    ap.add_argument("--yaw-rate", type=float, default=10.0, help="deg/s for each turn")
    a = ap.parse_args()
    print(mission(a.step_deg, a.hold_s, a.yaw_rate), end="")


if __name__ == "__main__":
    main()
