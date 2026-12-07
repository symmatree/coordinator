"""Fly a mission in ArduCopter SITL and report what each item did.

Starts SITL (`~/ardupilot/build/sitl/bin/arducopter`, the stock Copter defaults) at the house,
sets the named parameters to the FC's values from `ardupilot/rekon10-methodi.param`, uploads the
mission, takes off in Guided to `--takeoff-m`, switches to Auto, and records ATTITUDE (25 Hz),
LOCAL_POSITION_NED (10 Hz) and MISSION_CURRENT until the last item has run `--tail-s`. Per mission
item that became current: how long it was current, the heading at start and end, the time spent
turning (|yaw rate| > 2 deg/s) and still, and the horizontal drift. SITL is calm air and ideal
sensors: this checks what the mission commands do, not how the vehicle flies them in wind.

usage: python3 harness/sitl_mission/fly_mission.py <mission.waypoints> <run dir>
           [--takeoff-m 12] [--fc-params WP_YAW_BEHAVIOR,ATC_RATE_WPY_MAX,ATC_RATE_Y_MAX]

Writes <run dir>/trace.json (every sample) and <run dir>/items.json (the per-item report).
"""

import argparse
import json
import math
import os
import subprocess
import time
from pathlib import Path

import numpy as np
from pymavlink import mavutil, mavwp

REPO = Path(__file__).resolve().parents[2]
ARDUCOPTER = Path("~/ardupilot/build/sitl/bin/arducopter").expanduser()
COPTER_PARM = Path("~/ardupilot/Tools/autotest/default_params/copter.parm").expanduser()
HOME = "40.5325098,-80.0420550,357.2,323"  # the house, as map-test.waypoints' home line
INSTANCE = 3  # serial0 on tcp:5790, clear of the ExtNav bench's instances


def fc_values(names: list[str]) -> dict[str, float]:
    export = dict(line.split(",", 1) for line in (REPO / "ardupilot" / "rekon10-methodi.param").read_text().splitlines()
                  if "," in line and not line.startswith("#"))
    missing = [n for n in names if n not in export]
    assert not missing, f"not in the FC export: {missing}"
    return {n: float(export[n]) for n in names}


def connect(port: int):
    for _ in range(40):
        try:
            c = mavutil.mavlink_connection(f"tcp:127.0.0.1:{port}")
            if c.wait_heartbeat(timeout=5):
                return c
        except OSError:
            time.sleep(1)
    raise RuntimeError(f"no heartbeat on {port}")


def upload(c, path: str) -> int:
    wp = mavwp.MAVWPLoader()
    wp.load(path)
    c.waypoint_clear_all_send()
    time.sleep(1)
    c.waypoint_count_send(wp.count())
    sent = set()
    while len(sent) < wp.count():
        m = c.recv_match(type=["MISSION_REQUEST", "MISSION_REQUEST_INT"], blocking=True, timeout=10)
        assert m is not None, "mission upload stalled"
        w = wp.wp(m.seq)
        w.target_system, w.target_component = c.target_system, c.target_component
        c.mav.send(w)
        sent.add(m.seq)
    ack = c.recv_match(type="MISSION_ACK", blocking=True, timeout=10)
    assert ack is not None and ack.type == 0, f"mission not accepted: {ack}"
    return wp.count()


def fly(mission: str, run: Path, takeoff_m: float, params: dict[str, float], tail_s: float) -> list:
    run.mkdir(parents=True, exist_ok=True)
    (run / "eeprom.bin").unlink(missing_ok=True)
    sitl = subprocess.Popen([str(ARDUCOPTER), "--model", "quad", "--home", HOME, "--defaults", str(COPTER_PARM), "-I", str(INSTANCE)],
                            cwd=run, stdout=open(run / "sitl.log", "w"), stderr=subprocess.STDOUT)
    try:
        c = connect(5760 + 10 * INSTANCE)
        for k, v in params.items():
            c.mav.param_set_send(c.target_system, c.target_component, k.encode(), v, mavutil.mavlink.MAV_PARAM_TYPE_REAL32)
            time.sleep(0.3)
        for msg, hz in (("ATTITUDE", 25), ("LOCAL_POSITION_NED", 10), ("MISSION_CURRENT", 5)):
            c.mav.command_long_send(c.target_system, c.target_component, mavutil.mavlink.MAV_CMD_SET_MESSAGE_INTERVAL, 0,
                                    getattr(mavutil.mavlink, f"MAVLINK_MSG_ID_{msg}"), int(1e6 / hz), 0, 0, 0, 0, 0)
        n = upload(c, mission)
        for _ in range(120):  # arming waits for SITL's GPS and EKF
            c.set_mode("GUIDED")
            c.arducopter_arm()
            hb = c.recv_match(type="HEARTBEAT", blocking=True, timeout=2)
            if hb and hb.base_mode & mavutil.mavlink.MAV_MODE_FLAG_SAFETY_ARMED:
                break
            time.sleep(1)
        c.mav.command_long_send(c.target_system, c.target_component, mavutil.mavlink.MAV_CMD_NAV_TAKEOFF, 0, 0, 0, 0, 0, 0, 0, takeoff_m)
        t0 = time.time()
        while time.time() - t0 < 60:
            m = c.recv_match(type="LOCAL_POSITION_NED", blocking=True, timeout=2)
            if m and -m.z > takeoff_m - 0.5:
                break
        time.sleep(3)
        c.set_mode("AUTO")
        rows, last_seen, start = [], None, time.time()
        while time.time() - start < 3600:
            m = c.recv_match(type=["ATTITUDE", "MISSION_CURRENT", "LOCAL_POSITION_NED"], blocking=True, timeout=2)
            if m is None:
                continue
            t = time.time() - start
            if m.get_type() == "MISSION_CURRENT":
                rows.append(["cur", t, m.seq])
                if m.seq == n - 1 and last_seen is None:
                    last_seen = t
            elif m.get_type() == "ATTITUDE":
                rows.append(["att", t, math.degrees(m.yaw) % 360, math.degrees(m.yawspeed)])
            else:
                rows.append(["pos", t, m.x, m.y, m.z])
            if last_seen is not None and t > last_seen + tail_s:
                break
        return rows
    finally:
        sitl.terminate()


def items(rows: list, mission: str) -> list[dict]:
    cmds = {int(f[0]): int(f[3]) for f in (line.split("\t") for line in Path(mission).read_text().splitlines()[1:]) if len(f) > 3}
    att = np.array([r[1:] for r in rows if r[0] == "att"])
    pos = np.array([r[1:] for r in rows if r[0] == "pos"])
    spans, prev = [], None
    for _, t, s in (r for r in rows if r[0] == "cur"):
        if s != prev:
            spans.append([s, t])
            prev = s
    end = rows[-1][1]
    out = []
    for k, (s, a) in enumerate(spans):
        b = spans[k + 1][1] if k + 1 < len(spans) else end
        m = (att[:, 0] >= a) & (att[:, 0] < b)
        p = (pos[:, 0] >= a) & (pos[:, 0] < b)
        if not m.any():
            out.append({"seq": s, "cmd": cmds.get(s), "current_s": round(b - a, 2)})
            continue
        dt = float(np.median(np.diff(att[:, 0])))
        turning = np.abs(att[m, 2]) > 2
        drift = np.hypot(pos[p, 1] - pos[p, 1][0], pos[p, 2] - pos[p, 2][0]).max() if p.any() else None
        out.append({"seq": s, "cmd": cmds.get(s), "current_s": round(b - a, 2), "last": k + 1 == len(spans),
                    "yaw_start": round(float(att[m, 1][0]), 1), "yaw_end": round(float(att[m, 1][-1]), 1),
                    "turning_s": round(float(turning.sum() * dt), 2), "still_s": round(float((~turning).sum() * dt), 2),
                    "drift_m": None if drift is None else round(float(drift), 3)})
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("mission")
    ap.add_argument("run", type=Path)
    ap.add_argument("--takeoff-m", type=float, default=12.0)
    ap.add_argument("--fc-params", default="WP_YAW_BEHAVIOR,ATC_RATE_WPY_MAX,ATC_RATE_Y_MAX",
                    help="parameters set to the FC export's values before the mission")
    ap.add_argument("--tail-s", type=float, default=12.0, help="how long to keep recording once the last item is current")
    a = ap.parse_args()
    params = fc_values([p for p in a.fc_params.split(",") if p])
    rows = fly(a.mission, a.run, a.takeoff_m, params, a.tail_s)
    (a.run / "trace.json").write_text(json.dumps(rows))
    report = items(rows, a.mission)
    (a.run / "items.json").write_text(json.dumps({"mission": os.path.abspath(a.mission), "params": params, "items": report}, indent=1))
    for r in report:
        print(r)


if __name__ == "__main__":
    main()
