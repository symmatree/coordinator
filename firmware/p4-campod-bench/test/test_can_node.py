#!/usr/bin/env python3
"""can_node against pydronecan, with four pods on one bus of pipes.

    test_can_node.py <can_node_host binary> <dsdl>
"""

import collections
import os
import pathlib
import queue
import subprocess
import sys
import tempfile
import threading
import time

# pydronecan takes extra types from here as it is first imported.
os.environ["HOME"] = tempfile.mkdtemp()
(pathlib.Path.home() / "dronecan_vendor_specific_types").symlink_to(pathlib.Path(sys.argv[2]).resolve())

import dronecan  # noqa: E402
from dronecan.app.dynamic_node_id import CentralizedServer  # noqa: E402
from dronecan.app.node_monitor import NodeMonitor  # noqa: E402
from dronecan.driver.common import CANFrame  # noqa: E402
from dronecan.node import Node  # noqa: E402

CAMERA, PPS, TIME, ALIGNED = 1, 2, 4, 8


class Bus:
    """Everything one end sends reaches all the others."""

    def __init__(self, binary: str, pods: int) -> None:
        self.rx, self.said, self.frames = queue.Queue(), [], collections.Counter()
        self.pods = [subprocess.Popen([binary, str(i + 1)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                      text=True, bufsize=1) for i in range(pods)]
        for p in self.pods:
            threading.Thread(target=self.read, args=(p,), daemon=True).start()

    def put(self, line: str, but=None) -> None:
        for p in self.pods:
            if p is not but:
                p.stdin.write(line)

    def read(self, p) -> None:
        for line in p.stdout:
            if line.startswith("#"):
                self.said.append(line[2:].strip())
                continue
            i, data = line.rstrip("\n").split(" ")
            self.frames[self.pods.index(p)] += 1
            self.rx.put(CANFrame(int(i, 16), bytes.fromhex(data), True))
            self.put(line, but=p)

    def receive(self, timeout=None):
        try:
            return self.rx.get(timeout=timeout) if timeout is None or timeout > 0 else self.rx.get_nowait()
        except queue.Empty:
            return None

    def send(self, message_id, message, extended=False, canfd=False) -> None:
        self.put(f"{message_id:08x} {bytes(message).hex()}\n")

    def close(self) -> None:
        for p in self.pods:
            p.kill()


def main() -> None:
    bus = Bus(sys.argv[1], 4)
    node = Node(bus, node_id=100, node_info=dronecan.uavcan.protocol.GetNodeInfo.Response())
    monitor = NodeMonitor(node)
    server = CentralizedServer(node, monitor)
    status = {}

    def on_status(e) -> None:
        if e.transfer.source_node_id != 100:
            status[e.transfer.source_node_id] = e.message
    node.add_handler(dronecan.uavcan.protocol.NodeStatus, on_status)

    def wait(what: str, test, seconds: float = 10) -> None:
        until = time.time() + seconds
        while not test():
            assert time.time() < until, f"no {what}"
            node.spin(0.02)
        print("ok  ", what)

    wait("heartbeats from four pods, each with an address of its own", lambda: len(status) == 4, 40)
    wait("who each of them is", lambda: all(monitor.exists(n) and monitor.get(n).info for n in status), 10)
    boards = {bytes(monitor.get(n).info.hardware_version.unique_id) for n in status}
    assert boards == {bytes([i + 1]) * 16 for i in range(4)}, boards
    info = monitor.get(next(iter(status))).info
    assert str(info.name) == "campod.p4" and info.software_version.image_crc == 0x1122334455667788
    assert (info.hardware_version.major, info.hardware_version.minor) == (1, 3)

    s = dronecan.uavcan.protocol.NodeStatus()
    assert all(x.vendor_specific_status_code == CAMERA | PPS | ALIGNED and x.health == s.HEALTH_WARNING
               for x in status.values()), status
    t = dronecan.dronecan.protocol.GlobalTime()
    t.timestamp.usec = 1798840000400000
    node.broadcast(t)
    wait("the time known by all, and so ready",
         lambda: all(x.vendor_specific_status_code == CAMERA | PPS | ALIGNED | TIME and x.health == s.HEALTH_OK
                     for x in status.values()), 3)
    assert len(bus.said) == 4 and all(x.startswith("time 1798840000400000 age ") for x in bus.said), bus.said
    assert all(int(x.split()[-1]) < 50000 for x in bus.said), bus.said

    for name in ("2027-01-02-a-name-of-32-characters", ""):
        name = name[:32]
        bus.said.clear()
        node.broadcast(dronecan.thirdparty.campod.Record(stream_id=name))
        wait(f"all four told to record as '{name}'", lambda: bus.said == [f"record '{name}'"] * 4, 3)

    before = bus.frames.copy()
    node.spin(5)
    sent = {p: bus.frames[p] - before[p] for p in range(4)}
    assert all(4 <= n <= 6 for n in sent.values()), sent
    print("ok   one frame a second from each:", sent)
    server.close()
    bus.close()
    print("all ok")


if __name__ == "__main__":
    main()
