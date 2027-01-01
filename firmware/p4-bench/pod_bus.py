#!/usr/bin/env python3
"""The coordinator's end of the pods' bus: runs a list of steps, and writes down what the pods say.

    pod_bus.py <interface> <DSDL directory> <steps.json>     JSON lines on stdout

Hands out bus addresses, and 0.4 s into every second sends the time and what to record as. Settings once
set are sent again every 10 s, so that a pod that restarts gets them (docs/pod-model.md, "Retained"). Runs on
the coordinator, whose clock is on the PPS. Settings, restarts and updates go to every pod in "pods" (unique
IDs in hex; all that are there without it); what to record as goes to every pod on the bus:

    {"wait_for": 1, "steps": [
      {"at": 0, "set": {"exposure_lines": 760}},
      {"at": 2, "start": "led-1"},
      {"at": 32, "set": {"lock_offset_us": 4000}},
      {"at": 300, "note": "lights off"},
      {"at": 602, "stop": true},
      {"at": 603, "restart": true},
      {"at": 610, "update": "app.bin"}]}      a file beside the steps, sent as each pod asks for it

{"stop_serving": true} in a step cuts an update off, for testing.

"at" is in seconds from when wait_for pods were first seen. It ends once each pod has answered the last
step and has not been recording for "after" seconds (5). A pod is asked one thing at a time, up to three times;
one it never answers is written down as such, and "end" is then not ok.

"until_kept": an image ID ends it once every pod runs that image and has kept it; "end" is not ok if
that hasn't happened when "after" is up.

"other_pods": 3 puts as many more pods' status messages on the bus, for its load.
"""

import json
import os
import pathlib
import sys
import tempfile
import time

# pydronecan reads extra types from here as it is first imported.
os.environ["HOME"] = tempfile.mkdtemp()
(pathlib.Path.home() / "dronecan_vendor_specific_types").symlink_to(pathlib.Path(sys.argv[2]).resolve())

import dronecan  # noqa: E402
from dronecan.app.dynamic_node_id import CentralizedServer  # noqa: E402
from dronecan.app.file_server import FileServer  # noqa: E402
from dronecan.app.node_monitor import NodeMonitor  # noqa: E402
from dronecan.transport import TransferError  # noqa: E402

MY_ID = 120
SEND_AT = 0.4
SETTINGS_EVERY = 10


def say(kind: str, **what) -> None:
    print(json.dumps({"t": round(time.time(), 4), "kind": kind, **what}), flush=True)


def plain(message) -> dict:
    """A message's fields as JSON takes them."""
    out = {}
    for f in dronecan.get_fields(message):
        if f.startswith("_void"):
            continue
        v = getattr(message, f)
        out[f] = round(v, 3) if isinstance(v, float) else v if isinstance(v, (int, bool)) else str(v)
    return out


class Bench:
    def __init__(self, interface: str, plan: dict) -> None:
        info = dronecan.uavcan.protocol.GetNodeInfo.Response()
        info.name = "coordinator.pod_bus"
        self.node = dronecan.make_node(interface, node_id=MY_ID, node_info=info, bitrate=250000)
        self.monitor = NodeMonitor(self.node)
        self.ids = CentralizedServer(self.node, self.monitor, dynamic_node_id_range=(1, 119))
        self.plan, self.pods, self.status, self.info = plan, {}, {}, {}
        self.queue, self.unanswered = {}, 0  # by pod: what is still to be asked, the first of them asked
        self.record, self.settings, self.next_settings = "", {}, 0.0
        self.node.add_handler(dronecan.thirdparty.campod.PodStatus, self.on_status)
        self.node.add_handler(dronecan.uavcan.protocol.debug.LogMessage, self.on_log)
        self.files = FileServer(self.node, [str(pathlib.Path(sys.argv[3]).resolve().parent)])
        self.next_time = time.time() // 1 + 1 + SEND_AT

    def on_status(self, e) -> None:
        n = e.transfer.source_node_id
        self.status[n] = e.message
        entry = self.monitor.get(n) if self.monitor.exists(n) else None
        if entry and entry.info and self.info.get(n) is not entry.info:  # new, or it has restarted
            unique = bytes(entry.info.hardware_version.unique_id).hex()[:12]
            if unique in self.plan.get("pods", [unique]):
                self.info[n], self.pods[n] = entry.info, unique
                say("pod", pod=unique, node=n, image=f"{entry.info.software_version.image_crc:016x}")
        if n in self.pods:
            k = entry.status.vendor_specific_status_code if entry else 0
            say("status", pod=self.pods[n], **({"update_kib": k} if k else {}), **plain(e.message))

    def on_log(self, e) -> None:
        if (n := e.transfer.source_node_id) in self.pods:
            say("log", pod=self.pods[n], text=str(e.message.text))

    def spin(self, seconds: float) -> None:
        until = time.time() + seconds
        while (now := time.time()) < until:
            if now >= self.next_time:
                m = dronecan.dronecan.protocol.GlobalTime()
                m.timestamp.usec = int(time.time() * 1e6)
                self.node.broadcast(m)
                self.node.broadcast(dronecan.thirdparty.campod.Record(stream_id=self.record))
                for _ in range(self.plan.get("other_pods", 0)):
                    self.node.broadcast(dronecan.thirdparty.campod.PodStatus())
                    self.node.broadcast(dronecan.uavcan.protocol.debug.KeyValue(key="x", value=0.0))
                self.next_time = now // 1 + 1 + SEND_AT
                if now >= self.next_settings:
                    self.next_settings = now + SETTINGS_EVERY
                    for n in self.pods:
                        for name, value in self.settings.items():
                            self.node.request(self.setting(name, value), n, lambda e: None, timeout=1)
            try:
                self.node.spin(min(0.01, max(until - now, 0.001)))
            except TransferError as e:  # a frame lost on the way
                say("bad_transfer", why=str(e))

    def ask(self, n: int, what: str, request, show) -> None:
        q = self.queue.setdefault(n, [])
        q.append((what, request, show, []))
        if len(q) == 1:
            self.send_first(n)

    def send_first(self, n: int) -> None:
        what, request, show, tries = self.queue[n][0]

        def answered(e) -> None:
            tries.append(1)
            if e or len(tries) == 3:
                say(what, pod=self.pods[n], tries=len(tries), **(show(e.response) if e else {"answer": None}))
                self.unanswered += not e
                self.queue[n].pop(0)
            if self.queue[n]:
                self.send_first(n)
        self.node.request(request, n, answered, timeout=1)

    @staticmethod
    def setting(name: str, value: int):
        p = dronecan.uavcan.protocol.param
        return p.GetSet.Request(name=name, value=p.Value(integer_value=value))

    def do(self, step: dict) -> None:
        p = dronecan.uavcan.protocol
        if "start" in step:
            self.record = step["start"]
        if step.get("stop"):
            self.record = ""
        if "note" in step:
            self.node.broadcast(p.debug.LogMessage(text=step["note"]))
        self.settings |= step.get("set", {})
        for n in self.pods:
            for name, value in step.get("set", {}).items():
                self.ask(n, "set", self.setting(name, value),
                         lambda r, name=name, value=value: {"name": name, "asked": value,
                                                            "now": getattr(r.value, "integer_value", None)
                                                            if str(r.name) else None})
            if "update" in step:
                u = p.file.BeginFirmwareUpdate.Request(source_node_id=MY_ID)
                u.image_file_remote_path.path = step["update"]
                self.ask(n, "update", u, lambda r: {"error": r.error, "why": str(r.optional_error_message)})
            if step.get("restart"):
                q = p.RestartNode.Request()
                q.magic_number = q.MAGIC_NUMBER
                self.ask(n, "restart", q, lambda r: {"ok": bool(r.ok)})

    def run(self) -> bool:
        until = time.time() + self.plan.get("give_up", 60)
        while len(self.pods) < self.plan.get("wait_for", 1):
            if time.time() > until:
                say("failed", why=f"saw {len(self.pods)} pods", pods=list(self.pods.values()))
                return False
            self.spin(0.1)
        t0 = time.time()
        for step in sorted(self.plan["steps"], key=lambda s: s["at"]):
            self.spin(max(0.0, t0 + step["at"] - time.time()))
            say("step", **step)
            if step.get("stop_serving"):
                self.files.close()
            self.do(step)
        quiet, kept = time.time(), self.plan.get("until_kept")
        while time.time() < quiet + self.plan.get("after", 5):
            self.spin(0.1)
            if any(self.queue.values()) or any(self.status[n].doing != 0 or self.record for n in self.pods):
                quiet = time.time()
            if kept and all(f"{self.info[n].software_version.image_crc:016x}" == kept and
                            not self.status[n].on_trial for n in self.pods):
                return True
        return not self.unanswered and not kept


def main() -> None:
    bench = Bench(sys.argv[1], json.loads(pathlib.Path(sys.argv[3]).read_text()))
    ok = bench.run()
    say("end", ok=ok)
    sys.exit(not ok)


if __name__ == "__main__":
    main()
