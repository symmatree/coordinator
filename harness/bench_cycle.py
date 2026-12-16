#!/usr/bin/env python3
"""Drive the bench simulated-flight cycle, start to finish, the same way every time.

THE WAY TO RUN THIS IS THE WORKFLOW, not this file by hand: the `bench-simflight`
WorkflowTemplate in tiles (`tanka/environments/fleet-control/main.jsonnet`) is the declared
copy of the procedure, and it calls the stages below in order. Running the stages by hand is
how the cycle drifted trial to trial -- a wait skipped here, a different flight name there --
which is the whole reason it is declared now.

    argo submit --from workflowtemplate/bench-simflight -n fleet-control \
        -p flight=bench-20261017-simflight-11

Each stage is one step of that workflow, and each is a separate process that holds no state
between them. The measurement window is the workflow's `suspend` step rather than a sleep in
here: a suspended step has no pod, so nothing of ours is scheduled, logging or polling while
the cameras are being timed.

The waits that matter, and what each is for:

  every converge together -- a play runs in its own pod, so the fleet-wide cap on
    playbook runs is gone and the deploy takes one converge's time rather than one per node
  a reboot after converging -- a converge installs and pulls and starts nothing, so the
    reboot is the apply step. The FC reboots with the rest (`coord fc-reboot`, with the
    router stopped for the port), so its log for the run starts at that boot, as a
    flight's starts at power-on
  uptime going backwards before trusting any pod state -- the bus documents are retained,
    so a pod that is down still publishes its last reading
  the FC's log of the run, collected with the sessions -- its CAM edges are what put the
    pods on FC time. It opens at the deploy's FC reboot under LOG_DISARMED 1, because the
    FC discards a log opened under 3 that never sees an arm at its next boot; disarm puts
    3 back, and the collect's FC reboot, before the pods', closes the run's log
  every campod `ready`, not merely present -- warmup frames are not capture frames. That
    is pod-link's verdict: every sensor the pod detected ready, the camera warm, synced and
    settled, and chrony on the 1 Hz, because a window that opens early spends its head
    discarding or misaligning frames. The coordinator is not waited on: no OAK is attached
    for this flight (READY_NODES). Nor is a campod that detected nothing -- camera
    `absent` and no accelerometer -- since pod-link publishes no `ready` for it to wait on;
    the cycle names it and runs without it
  radio closed after the reboot on every node the roster reaches via the coordinator, and
    confirmed closed before the ready wait -- the window and the collect then run with
    that pod's WiFi off; its next converge opens it again
  the window as a start and a stop through the FC (`coord collect`, relayed by the router,
    echoed by the FC's payload-collect.lua), the path a mission's markers take, with
    nothing stopped -- the router keeps the FC link, so the window's tlog, timesync and
    fc_time are recorded, and the arm waits for the FC's echo (coordinator#914, #970)
  nothing touched during the window -- every command on a 417 MiB board evicts the
    camera's working set, and timing is what is under test

Environment, all of which the fleet-control pod already has:
  FLEET_URL             the API (default below)
  FLEET_SSH_KEY         private key that reaches pi@coordinator -- for the FC reboots,
                        LOG_DISARMED and `coord collect`, none of which has an API verb
  FLEET_SSH_USER        login account on the device (default pi)
"""
from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import pathlib
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request

FLEET_URL = os.environ.get("FLEET_URL", "https://fleet.tiles.symmatree.com")
CAMPODS = ("campod-se", "campod-sw", "campod-ne", "campod-nw")
# Every box the cycle converges, reboots, waits on and collects from. The coordinator is a
# capture node too since oak-capture (#609): its session holds the OAK's frames and IMU
# beside the router's tlog and timesync. blackfly is not on the vehicle for this flight.
NODES = ("coordinator", *CAMPODS)
# The nodes that have to be ready before the window opens. Not the coordinator: no OAK is
# attached for this flight, so it has nothing to be ready, but its session (the tlog,
# timesync) is still converged, rebooted and collected with the rest.
READY_NODES = CAMPODS
# The coordinator last: the campods are reached through it, both the bus reboot (its broker)
# and the ssh fallback (its hop), so a pod asked after it is gone cannot be reached
# (bench-20261206-four-pods: campod-nw's reboot 502'd with the coordinator's ssh refused).
REBOOT_ORDER = (*CAMPODS, "coordinator")
# The window is a start and a stop of collection from the coordinator (`coord collect`),
# which the router relays to the FC and the FC echoes as the "collect" the payload captures
# from: the same path a mission's markers take (coordinator#970). The router writes the
# echo here; the stage waits for it, so the window opens only once the whole chain has.
FC_COLLECT_FILE = "/var/lib/coordinator/ipc/fc_collect"
COLLECT_ECHO_S = 30
# The unit that holds the FC's port, stopped by name so `coord fc-reboot` and
# `coord fc-params` can reach the FC.
FC_TALKER_UNIT = "coordinator-mavlink"
# LOG_DISARMED for the run's log, and the value the FC flies with (ardupilot/inputs). The FC
# marks a log for discard when it OPENS it, if LOG_DISARMED is 3 then
# (AP_Logger_File::start_new_log), and deletes a marked log at the next boot; a bench log
# never sees an arm. So the run's log opens under 1 and is kept; the value goes back to 3
# at disarm, before the collect's FC reboot opens the next log.
LOG_DISARMED_BENCH = 1
LOG_DISARMED_FLOWN = 3


def set_log_disarmed(value: int) -> str:
    """The command on the coordinator that sets LOG_DISARMED: one PARAM_SET and its answer,
    no export. Needs the router stopped."""
    return f"sudo coord fc-params set LOG_DISARMED {value}"


def reboot_vehicle(key: str, fc_steps: str, fc_said: str) -> None:
    """Reboot every node in REBOOT_ORDER, with `fc_steps` run on the coordinator just before
    its own reboot.

    The FC commands run on the coordinator and its boot starts the router again, so they go
    between the campods' reboot requests and the coordinator's; nothing else waits on them.
    """
    for node in REBOOT_ORDER:
        if node == "coordinator":
            ssh_coordinator(key, fc_steps)
            log(f"FC: {fc_said}")
        api(f"/nodes/{node}/reboot", method="POST", timeout=180)
        log(f"{node}: rebooting")


def log(msg: str) -> None:
    print(f"[bench] {msg}", flush=True)


# The image writes its own provenance here, in the #326 manifest format, because a process
# cannot read its own image labels.
CONTAINER_IMAGE = "/etc/container-image"


def build_revision(path: str = CONTAINER_IMAGE) -> str | None:
    """The commit this image was built from, or None if there is no manifest to read.

    A local run has none, which is not an error -- it means "not from an image".
    """
    try:
        text = pathlib.Path(path).read_text()
    except OSError:
        return None
    match = re.search(r'^ORG_OPENCONTAINERS_IMAGE_REVISION="?([0-9a-f]{7,40})"?',
                      text, re.MULTILINE)
    return match.group(1) if match else None


def api(path: str, method: str = "GET", timeout: int = 300, body: dict | None = None):
    data = None if body is None else json.dumps(body).encode()
    # Named, so fleet-control's request log can tell this script from the page and from curl.
    headers = {"User-Agent": "bench_cycle"}
    if data is not None:
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(f"{FLEET_URL}{path}", method=method, data=data, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as fh:
            return json.loads(fh.read() or b"null")
    except urllib.error.HTTPError as exc:
        body = exc.read().decode("utf-8", "replace")[:300]
        raise SystemExit(f"{method} {path} -> {exc.code}: {body}") from exc


# ---- pure helpers, so the parts that decide things are testable without a fleet ---------

def pick_session(sessions: list[dict]) -> dict | None:
    """The run's own session: newest CLOSED one by last_activity_utc.

    NOT by file count, and NOT by first/last_utc. Those are sidecar-derived, so they are
    null for a session with no frames and the image's build epoch for frames written
    before chrony's step -- picking by either chose the wrong session in three trials,
    once losing a four-minute window to a 23-second boot. last_activity_utc is an mtime
    across the boot's captures and its collectd tree (coordinator#525).
    """
    closed = [s for s in sessions if not s.get("open") and s.get("last_activity_utc")]
    if not closed:
        return None
    return max(closed, key=lambda s: s["last_activity_utc"])


def is_fresh(pods: list[dict], uptime_before: float, expected: int = len(NODES)) -> bool:
    """Did these pods actually reboot?

    Uptime going BACKWARDS, not "a document exists". The bus documents are retained, so a
    pod that is down still publishes its last state -- a check for presence declared the
    cameras up while the pods were mid-reboot, and the run started against stale data.

    EVERY NODE, COUNTED. On 2026-10-18 this passed on one: collect reboots the coordinator
    too, the broker runs there, and the retained documents are gone until each pod
    republishes -- so campod-se came back and published while campod-sw, whose reboot had
    actually failed, was simply absent. `all()` over one pod is true, and the stage reported
    "a fresh boot on both campods: ok" while meaning one. pods_ready counts; this did not.
    """
    if len(pods) != expected:
        return False
    ups = [(p.get("raw") or {}).get("as_of_boot_s") for p in pods]
    return bool(ups) and all(u is not None and u < uptime_before for u in ups)


def pods_ready(pods: list[dict], expected: int = len(READY_NODES)) -> bool:
    """Every pod ready, which is the pod's own word for "arming now works".

    ONE FIELD, AND NOT ASSEMBLED HERE. The pod's `ready` is pod-link's verdict over every
    sensor the pod detected and its clock (containers/pod-link, podReady), and the front
    panel names the pod in upper case on the same field, so the two cannot come to mean
    different things by it.

    Why it matters that the wait is real: the window of 2026-10-18T22:40 opened 18.5 s
    early, 38 frames on each pod recorded `sync_wait` and were discarded, and that run kept
    232 frames where its neighbours kept 248 and 250.
    """
    waited = [p for p in pods if not detected_nothing(p)]
    return len(pods) == expected and bool(waited) and all(
        (p.get("raw") or {}).get("ready") is True for p in waited)


def detected_nothing(pod: dict) -> bool:
    """The pod's camera reported `absent` and pod-link published no `ready`.

    pod-link leaves `ready` out only when no sensor was detected (podReady). A document
    with no `ready` and no camera section yet is a pod still starting, which is waited on.
    """
    raw = pod.get("raw") or {}
    return "ready" not in raw and (raw.get("camera") or {}).get("camera") == "absent"


# ---- fleet interaction -----------------------------------------------------------------

def fleet_pods() -> list[dict]:
    """The status documents of every node in the cycle, including the coordinator's."""
    pods = api("/pods", timeout=60).get("pods", [])
    return sorted((p for p in pods if (p.get("node") or "") in NODES),
                  key=lambda p: p["node"])


def oldest_boot() -> float:
    """The lowest uptime on the bus, the reference `is_fresh` wants to see go backwards."""
    return min((p.get("raw") or {}).get("as_of_boot_s") or 0 for p in fleet_pods())


def wait_for(what: str, check, timeout_s: int, every_s: int = 15):
    """Poll until the check passes, or the time is up.

    A FAILING POLL IS NOT A FAILED WAIT. `collect` reboots the coordinator, which is where
    the pod bus broker runs, and then waits for the campods to come back -- so /pods answers
    502 `connack timeout` for as long as the broker's own host is down. That is the expected
    middle of this stage, and treating it as fatal killed a cycle whose window had already
    completed. The last error is carried into the timeout message instead, so a wait that
    really never came good still says why.
    """
    deadline = time.monotonic() + timeout_s
    last_error = None
    while time.monotonic() < deadline:
        try:
            got = check()
        except SystemExit as exc:  # api() raises this for any HTTP error
            last_error = str(exc)
            got = None
        if got:
            log(f"{what}: ok")
            return got
        time.sleep(every_s)
    raise SystemExit(f"[bench] timed out waiting for {what} after {timeout_s}s"
                     + (f"; last error was {last_error}" if last_error else ""))


def watch_workflow(name: str, label: str, timeout_s: int = 3600) -> None:
    """Poll a workflow to completion. Branches on `phase`, which Argo owns.

    No line scanning: the steps' output is their pods' logs, collected into Loki rather
    than routed through the service, and a step that fails fails the workflow. So the
    phase IS the answer. Converges and collects alike (coordinator#566): a converge is a
    workflow the service submitted and nothing more, so the same poll follows both.

    The wall clock IS the bound for a workflow that never gets a pod. On 2026-10-17 a
    missing WorkflowTaskResult CRD held a converge in `Pending` indefinitely with nothing
    in its phase to say so; coordinator#543 would have failed it in the submitter after
    five minutes and was withdrawn, because the converge did eventually run when the CRD
    landed -- so a short deadline would have recorded a success as a failure. An hour is
    long enough for a collect too: 336 and 361 MB took about seven minutes each on
    2026-10-18, and a full card is larger.
    """
    finished = {"Succeeded", "Failed", "Error"}
    said = None
    deadline = time.monotonic() + timeout_s
    while True:
        wf = api(f"/workflows/{name}", timeout=60)
        phase = wf.get("phase")
        if phase != said:
            log(f"  {label}: {phase}{': ' + wf['message'] if wf.get('message') else ''}")
            said = phase
        if phase in finished:
            if phase != "Succeeded":
                raise SystemExit(f"[bench] {label} ended {phase}: {wf.get('message') or ''} "
                                 f"{wf.get('url') or ''}")
            log(f"{label}: succeeded")
            return
        if time.monotonic() > deadline:
            raise SystemExit(
                f"[bench] {label} still {phase} after {timeout_s}s; {wf.get('url') or ''}")
        time.sleep(20)


def ssh_coordinator(key: str, command: str) -> str:
    # `host`, which is what the roster calls it, defaulting to the node name -- the field is
    # optional there and the name is also a usable address. This read `n["address"]`, a
    # field the roster has never had, so every arm and disarm failed with "the coordinator
    # has no address in the inventory".
    host = next((n.get("host") or n["name"] for n in api("/nodes", timeout=60)
                 if n["name"] == "coordinator"), None)
    if not host:
        raise SystemExit("[bench] the roster has no coordinator")
    user = os.environ.get("FLEET_SSH_USER", "pi")
    done = subprocess.run(
        ["ssh", "-i", key, "-o", "BatchMode=yes", "-o", "ConnectTimeout=20",
         "-o", "StrictHostKeyChecking=accept-new", f"{user}@{host}", command],
        capture_output=True, text=True)
    if done.returncode != 0:
        # A SystemExit rather than a CalledProcessError: this is a reachability fact, and a
        # python traceback in the run record buries it under twelve lines of frames.
        raise SystemExit(f"[bench] ssh {user}@{host} failed ({done.returncode}): "
                         f"{(done.stderr or '').strip()[:200]}")
    return done.stdout.strip()


# ---- the stages, one per workflow step --------------------------------------------------

def stage_deploy(key: str) -> None:
    before = oldest_boot()
    # ALL AT ONCE. A play runs in its own pod, so each further converge costs the service a
    # submit rather than another ansible interpreter in its memory -- the reason the
    # fleet-wide cap existed. Submitted together, then watched in turn; a later watch
    # returns immediately if that workflow has already finished.
    #
    # A node reached via the coordinator has its radio opened before its play is submitted,
    # which takes up to pod-link's status period, so the submits run side by side.
    with concurrent.futures.ThreadPoolExecutor(len(NODES)) as pool:
        subs = dict(zip(NODES, pool.map(
            lambda n: api(f"/nodes/{n}/converge", method="POST", timeout=180), NODES)))
    workflows = {}
    for node, sub in subs.items():
        workflows[node] = sub["workflow"]
        log(f"{node}: converge {sub['workflow']} ({sub.get('playbook')} from "
            f"{(sub.get('revision') or '')[:10]})")
    for node, name in workflows.items():
        try:
            watch_workflow(name, f"{node} converge")
        except SystemExit:
            # Submitting both means a failure here leaves the other one RUNNING and
            # unwatched -- serial never submitted it at all. Name it and say what it is
            # doing, so the operator is not left to find a converge nobody mentioned.
            for other, other_name in workflows.items():
                if other == node:
                    continue
                try:
                    phase = api(f"/workflows/{other_name}", timeout=60).get("phase")
                except SystemExit:
                    phase = "unknown -- the API did not answer"
                log(f"{other} converge {other_name} is {phase} and no longer watched")
            raise
    # The FC reboots with the rest, so its log for this run starts at this boot, as a
    # flight's does at power-on, and under LOG_DISARMED 1 so it is kept: the value when a
    # log opens decides whether it is. The router holds the port, so it stops first.
    reboot_vehicle(key, f"sudo systemctl stop {FC_TALKER_UNIT} && "
                        f"{set_log_disarmed(LOG_DISARMED_BENCH)} && sudo coord fc-reboot",
                   f"LOG_DISARMED {LOG_DISARMED_BENCH}, rebooted")
    wait_for("a fresh boot on every node",
             lambda: is_fresh(fleet_pods(), before) and fleet_pods(), 900)
    # Radio closed for the window and the collect on every node reached via the coordinator.
    # AFTER the reboot: the broker keeps retained desires in memory on the coordinator, so
    # one published before the coordinator reboots is gone when the pods come back
    # (docs/pod-bus.md), and pod-link applies a desire on its next status pass, not at once.
    closing = [n["name"] for n in api("/nodes", timeout=60) if n.get("via") and n["name"] in NODES]
    for name in closing:
        api(f"/nodes/{name}/radio?desired=closed", method="POST", timeout=60)
    if closing:
        wait_for(f"radio closed on {', '.join(closing)}",
                 lambda: all((p.get("raw") or {}).get("radio") == "closed"
                             for p in fleet_pods() if p["node"] in closing), 300)
    wait_for("every campod ready (detected sensors ready, chrony on the 1 Hz)",
             lambda: pods_ready([p for p in fleet_pods() if p["node"] in READY_NODES]),
             900)
    for p in fleet_pods():
        if p["node"] in READY_NODES and detected_nothing(p):
            log(f"  {p['node']}: detected no sensor, not waited on")
    for p in fleet_pods():
        cam = (p.get("raw") or {}).get("camera") or {}
        log(f"  {p['node']}: camera ready at mono {cam.get('ready_at_mono_s')}s")


def stage_arm(key: str) -> None:
    # Opens the window with a start through the FC, and waits for the FC's echo to reach
    # the router's collect file: the window opens only once the whole chain has. Nothing
    # is stopped, so the window's FC records (tlog, timesync, fc_time) run through it.
    ssh_coordinator(key, "sudo coord collect start")
    wait_for("the FC to echo the start",
             lambda: ssh_coordinator(key, f"cat {FC_COLLECT_FILE}").strip() == "1", COLLECT_ECHO_S, 2)
    log("FC: collecting. The window is the workflow's suspend step, so nothing of ours "
        "runs during it")


def stage_disarm(key: str) -> None:
    # RETRIED, because this also runs as the workflow's onExit handler -- and the thing it
    # most needs to survive is a cycle that failed during `collect`, which reboots the
    # coordinator. Disarming has to actually land, so it waits for the box rather than
    # reporting that a rebooting machine would not answer.
    wait_for("the coordinator to take the disarm",
             lambda: ssh_coordinator(key, "sudo coord collect stop") or True, 300, 20)
    # Not fatal: as the onExit handler after a failure the router may not be running, and
    # LOG_DISARMED still has to go back below. A router that starts writes the file 0.
    try:
        wait_for("the FC to echo the stop",
                 lambda: ssh_coordinator(key, f"cat {FC_COLLECT_FILE}").strip() == "0",
                 COLLECT_ECHO_S, 2)
    except SystemExit as exc:
        log(f"FC: no stop echo ({exc}); going on to LOG_DISARMED")
    # LOG_DISARMED back to the value the FC flies with, here because this is also the
    # onExit handler: a cycle that fails anywhere still leaves the FC as it flies. The
    # router stays stopped until the collect's coordinator reboot.
    wait_for("the FC to take LOG_DISARMED back",
             lambda: ssh_coordinator(key, f"sudo systemctl stop {FC_TALKER_UNIT} && "
                                          f"{set_log_disarmed(LOG_DISARMED_FLOWN)}") or True, 300, 20)
    log(f"FC: collection stopped, LOG_DISARMED {LOG_DISARMED_FLOWN}; 20s for the writers to close out")
    time.sleep(20)


def pick_fc_log(logs: list) -> "dict | None":
    """The run's FC log: the newest but one. The newest is the boot the collect's FC
    reboot started."""
    ordered = sorted(logs, key=lambda entry: entry["id"])
    return ordered[-2] if len(ordered) >= 2 else None


def stage_collect(flight: str, key: str) -> None:
    before = oldest_boot()
    # The FC's reboot closes the run's log at the end of the window, as a flight's
    # power-off does, so the log does not run on through the reboots and waits. The log
    # the FC opens next is under LOG_DISARMED 3 again and goes at its next boot. The
    # router is stopped from the disarm stage.
    reboot_vehicle(key, f"sudo systemctl stop {FC_TALKER_UNIT} && sudo coord fc-reboot",
                   "rebooted, closing the run's log")
    log("every node rebooting -- this is what makes the data durable, since the router's "
        "own disarm sync() cannot run with the router stopped")
    wait_for("a fresh boot on every node",
             lambda: is_fresh(fleet_pods(), before) and fleet_pods(), 900)
    time.sleep(60)
    targets = []
    for node in NODES:
        sessions = api(f"/nodes/{node}/sessions", timeout=300).get("sessions", [])
        best = pick_session(sessions)
        if not best:
            log(f"{node}: no closed session with an activity stamp")
            continue
        log(f"{node}: {best['session'][:8]} "
            f"(activity {best['last_activity_utc']}, frames {best.get('frames')})")
        targets.append({"node": node, "kind": "session", "id": best["session"]})
    if not targets:
        raise SystemExit("[bench] no node had a closed session to collect")
    # The run's FC log, closed by the FC reboot above and kept because it opened under
    # LOG_DISARMED 1. Pulled in the same workflow as the sessions.
    fc_log = pick_fc_log(api("/nodes/coordinator/fc-logs", timeout=300).get("logs", []))
    if fc_log is None:
        log("FC: no log to collect")
    else:
        log(f"FC: log {fc_log['id']}, {fc_log.get('bytes')} bytes")
        targets.append({"node": "coordinator", "kind": "fc-log", "id": fc_log["id"]})

    # ONE WORKFLOW, A STEP PER NODE. The transfers are this stage's long pole and they used
    # to run one after the other because the service moved the bytes itself -- 336 and 361 MB
    # landing at 18:23 and 18:30 on 2026-10-18. In pods of their own they go at once, and
    # each writes its own record into the flight's collected/, so nothing has to be merged.
    sub = api(f"/flights/{flight}/collect", method="POST",
              body={"targets": targets}, timeout=180)
    log(f"collect {sub['workflow']}")
    log(f"  {sub['url']}")
    watch_workflow(sub["workflow"], "collect")
    log(f"collected into {flight}; read each session's manifests/ FIRST to see which image "
        "wrote it, then journal.log, then the sidecars")


STAGES = ("deploy", "arm", "disarm", "collect")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("stage", choices=STAGES, help="which step of the workflow to run")
    ap.add_argument("--flight", help="flight directory name; required by `collect`")
    ap.add_argument("--ssh-key", default=os.environ.get("FLEET_SSH_KEY", "/secrets/ssh/id"),
                    help="key that reaches the coordinator, for the FC reboots, LOG_DISARMED and coord collect")
    args = ap.parse_args()

    # WHICH BUILD IS RUNNING, first line, the way run-playbook.sh prints `[step] driver`.
    # bench-simflight-g4pd2 failed printing an error message the fix under test had already
    # replaced: the step image's tag floats, the node had a cached one, and nothing in the
    # run record said which copy ran. A version that has to be deduced from the wording of
    # an error message is not recorded at all.
    rev = build_revision()
    log(f"stage {args.stage}, from {rev or 'no image manifest -- a local run'}")

    if args.stage == "deploy":
        stage_deploy(args.ssh_key)
    elif args.stage == "arm":
        stage_arm(args.ssh_key)
    elif args.stage == "disarm":
        stage_disarm(args.ssh_key)
    elif args.stage == "collect":
        if not args.flight:
            ap.error("collect needs --flight")
        stage_collect(args.flight, args.ssh_key)
    return 0


if __name__ == "__main__":
    sys.exit(main())
