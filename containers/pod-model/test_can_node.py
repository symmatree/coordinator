#!/usr/bin/env python3
"""can_node against pydronecan, the library the coordinator uses, with two pods on one bus of pipes.

    test_can_node.py <can_node_host binary> <dsdl>
"""

import os
import pathlib
import queue
import subprocess
import sys
import tempfile
import threading
import time

# pydronecan takes extra types from here as it is first imported. load_dsdl() later replaces the standard
# types, and its own node monitor and ID server go on listening for the old ones.
os.environ["HOME"] = tempfile.mkdtemp()
(pathlib.Path.home() / "dronecan_vendor_specific_types").symlink_to(pathlib.Path(sys.argv[2]).resolve())

import dronecan  # noqa: E402
from dronecan.app.dynamic_node_id import CentralizedServer  # noqa: E402
from dronecan.app.file_server import FileServer  # noqa: E402
from dronecan.app.node_monitor import NodeMonitor  # noqa: E402
from dronecan.driver.common import CANFrame  # noqa: E402
from dronecan.node import Node  # noqa: E402


class Bus:
    """Everything one end sends reaches all the others."""

    def __init__(self, binary: str, pods: int) -> None:
        self.rx, self.said = queue.Queue(), []
        self.pods = [subprocess.Popen([binary, str(i + 1)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                      text=True, bufsize=1) for i in range(pods)]
        for p in self.pods:
            threading.Thread(target=self.read, args=(p,), daemon=True).start()

    def put(self, line: str, but=None) -> None:
        for p in self.pods:
            if p is not but and p.poll() is None:
                try:
                    p.stdin.write(line)
                except BrokenPipeError:
                    pass

    def read(self, p) -> None:
        for line in p.stdout:
            if line.startswith("#"):
                self.said.append((self.pods.index(p), line[2:].strip()))
                continue
            i, data = line.rstrip("\n").split(" ")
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
    bus = Bus(sys.argv[1], 2)
    node = Node(bus, node_id=100, node_info=dronecan.uavcan.protocol.GetNodeInfo.Response())
    monitor = NodeMonitor(node)
    server = CentralizedServer(node, monitor)

    def wait(what: str, test, seconds: float = 10) -> None:
        until = time.time() + seconds
        while not test():
            assert time.time() < until, f"no {what}"
            node.spin(0.02)
        print("ok  ", what)

    def ask(request, to: int):
        got = []
        node.request(request, to, got.append)
        wait(f"answer to {dronecan.get_dronecan_data_type(request).full_name}", lambda: got, 3)
        assert got[0] is not None, "timed out"
        return got[0].response

    status = {}
    node.add_handler(dronecan.thirdparty.campod.PodStatus, lambda e: status.__setitem__(e.transfer.source_node_id, e.message))
    wait("status from two pods, each with its own ID", lambda: len(status) == 2, 20)
    ids = sorted(status)
    s = status[ids[0]]
    assert (s.second, s.offset_us, s.chip_celsius, s.card_free_mb, s.never_split) == (1798176061, -12.5, -7, 61000, 65535), s

    info = ask(dronecan.uavcan.protocol.GetNodeInfo.Request(), ids[0])
    assert str(info.name) == "campod.p4" and info.software_version.image_crc == 0x1122334455667788
    unique = bytes(info.hardware_version.unique_id)
    pod = unique[0] - 1
    assert (info.hardware_version.major, info.hardware_version.minor) == (1, 3)
    assert unique == bytes([pod + 1]) * 16

    p = dronecan.uavcan.protocol.param
    r = ask(p.GetSet.Request(index=1), ids[0])
    assert (str(r.name), r.value.integer_value, r.min_value.integer_value) == ("lock_offset_us", 0, -400000), r
    r = ask(p.GetSet.Request(name="exposure_lines", value=p.Value(integer_value=760)), ids[0])
    assert r.value.integer_value == 760, r
    r = ask(p.GetSet.Request(name="exposure_lines", value=p.Value(integer_value=0)), ids[0])
    assert r.value.integer_value == 760, "a value out of range was taken"
    assert not str(ask(p.GetSet.Request(name="nothing"), ids[0]).name)
    wait("the setting in that pod's status only",
         lambda: status[ids[0]].exposure_lines == 760 and status[ids[1]].exposure_lines == 38, 3)

    # Retained: sent every second, it is acted on once.
    R = dronecan.thirdparty.campod.Record
    for _ in range(3):
        node.broadcast(R(stream_id="2027-01-01-flight_1"))
        node.spin(0.05)
    wait("the stream ID in both pods' status",
         lambda: all(str(status[i].wanted) == "2027-01-01-flight_1" for i in ids), 3)
    assert sorted(x for x in bus.said if "record=" in x[1]) == [(i, 'told record="2027-01-01-flight_1"') for i in (0, 1)]
    node.broadcast(R(stream_id="no/slashes"))
    node.broadcast(R(stream_id=""))
    wait("nothing wanted", lambda: all(str(status[i].wanted) == "" for i in ids), 3)

    t = dronecan.dronecan.protocol.GlobalTime()
    t.timestamp.usec = 1798176061400000
    node.broadcast(t)
    wait("the time at both pods", lambda: sum(x[1].startswith("time 1798176061400000 age") for x in bus.said) == 2, 3)
    assert all(int(x[1].split()[-1]) < 50000 for x in bus.said if x[1].startswith("time")), bus.said

    # Notes are the coordinator's, which is whoever sends the time; the other pod's log lines are not.
    L = dronecan.uavcan.protocol.debug.LogMessage
    heard = []
    node.add_handler(L, lambda e: heard.append((e.transfer.source_node_id, str(e.message.text))))
    node.broadcast(L(text='the "left" one is taped'))
    wait("the note at both", lambda: sum(x[1] == 'note "the \\"left\\" one is taped"' for x in bus.said) == 2, 3)
    wait("it on the bus from both, as their log has it",
         lambda: {i for i, text in heard if text.startswith("note ")} == set(ids), 15)
    assert sum(x[1].startswith("note") for x in bus.said) == 2, bus.said

    F = dronecan.uavcan.protocol.file
    r = ask(F.GetDirectoryEntryInfo.Request(entry_index=1), ids[0])
    assert r.error.value == 0 and str(r.entry_full_path.path) == "b.p4s", r
    assert ask(F.GetDirectoryEntryInfo.Request(entry_index=2), ids[0]).error.value == r.error.NOT_FOUND
    q = F.Delete.Request()
    q.path.path = "b.p4s"
    assert ask(q, ids[0]).error.value == 0
    assert ask(q, ids[0]).error.value == r.error.NOT_FOUND

    # Updates: a whole one, whose length is a multiple of a read's; one the pod turns down at the end; and
    # one whose source goes quiet.
    U = dronecan.uavcan.protocol.file.BeginFirmwareUpdate.Request
    where = pathlib.Path(tempfile.mkdtemp())
    files = FileServer(node, [str(where)])

    def update(n: int, to: int):
        data = bytes((i * 7 + i // 256) % 256 for i in range(n))
        (where / f"{n}.bin").write_bytes(data)
        q = U(source_node_id=100)
        q.image_file_remote_path.path = f"{n}.bin"
        assert ask(q, to).error == 0
        total = 0
        for b in data:
            total = (total * 31 + b) % 2**32
        return total

    total = update(1000, ids[0])
    wait("an update turned down at its end", lambda: bus.said[-2:] ==
         [(pod, f"update end 1000 {total}"), (pod, 'update given up why="not an image"')], 10)
    update(100000, ids[0])
    q = U(source_node_id=100)
    q.image_file_remote_path.path = "1000.bin"
    assert ask(q, ids[0]).error == 2, "a second update was begun"
    files.close()
    wait("an update given up when its source goes quiet", lambda: bus.said[-1][1] == 'update given up why="no answer from its source"', 15)
    files = FileServer(node, [str(where)])
    total = update(51200, ids[1])
    wait("a whole update, and the restart into it",
         lambda: (1 - pod, f"update end 51200 {total}") in bus.said and bus.pods[1 - pod].poll() == 0, 20)

    Q = dronecan.uavcan.protocol.RestartNode.Request
    assert not ask(Q(magic_number=1), ids[0]).ok
    assert ask(Q(magic_number=Q().MAGIC_NUMBER), ids[0]).ok
    wait("the restart", lambda: bus.pods[pod].poll() == 0, 3)
    server.close()
    bus.close()
    print("all ok")


if __name__ == "__main__":
    main()
