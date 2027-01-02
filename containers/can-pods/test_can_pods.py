#!/usr/bin/env python3
"""can_pods against a second DroneCAN node, over the library's UDP multicast bus.

Run at image build. No CAN hardware and no kernel CAN.
"""
import json
import os
import tempfile
import time

import dronecan
from dronecan import transport, uavcan

import can_pods

BUS = "mcast:7"
BOARD = bytes(range(16))
failures = 0


def check(label, cond, detail=""):
    global failures
    print(f"{'ok  ' if cond else 'FAIL'} {label} {'' if cond else detail}")
    failures += not cond


def doc(**over):
    d = {"boot_id": "b", "as_of_mono_s": 100.0, "edge": True, "state": "ok",
         "time": "2027-01-01T21:22:32"}
    d.update(over)
    return d


def test_named_pulse():
    check("a pulse is named by the chip's second",
          can_pods.named_pulse(doc(), "b") == (1798838552, 100.0),
          can_pods.named_pulse(doc(), "b"))
    for why, d in (("another boot's file", doc(boot_id="a")), ("no pulse", doc(edge=False)),
                   ("a chip that lost its time", doc(state="reset")),
                   ("a dark chip", {"boot_id": "b", "edge": False, "state": "no_response"})):
        check(f"nothing is named from {why}", can_pods.named_pulse(d, "b") is None)


def test_time_sender(tmp):
    path, sent, now = os.path.join(tmp, "s"), [], [100.0]
    t = can_pods.TimeSender(sent.append, "b", path, clock=lambda: now[0])
    t.poll()
    check("no file, nothing sent", sent == [])
    json.dump(doc(), open(path, "w"))
    for now[0] in (100.1, 100.39, 100.41, 100.5, 100.69, 100.9, 103.0):
        t.poll()
    check("a pulse is sent once, and not early", sent == [1798838552], sent)
    json.dump(doc(as_of_mono_s=110.0), open(path, "w"))
    now[0] = 110.8
    t.poll()
    check("a pulse noticed late is not sent", len(sent) == 1, sent)


def send_anonymous(node, payload):
    """The library only broadcasts from a node that has an address already."""
    for f in transport.Transfer(payload=payload, source_node_id=0, discriminator=1234,
                                transfer_id=0, transfer_priority=30).to_frames():
        node.can_driver.send(f.message_id, f.bytes, extended=True)


def ask_for_address(node, want_s):
    """A pod's side: the board ID in three parts, each answered with what was heard so far."""
    got = []
    heard = [b""]

    def on_reply(e):
        uid = bytes(e.message.unique_id)
        if e.transfer.source_node_id and BOARD.startswith(uid):
            heard[0] = uid
            if len(uid) == 16:
                got.append(e.message.node_id)

    handle = node.add_handler(uavcan.protocol.dynamic_node_id.Allocation, on_reply)
    end = time.monotonic() + want_s
    while not got and time.monotonic() < end:
        offset = len(heard[0]) if len(heard[0]) < 16 else 0
        req = uavcan.protocol.dynamic_node_id.Allocation()
        req.first_part_of_unique_id = offset == 0
        req.unique_id.from_bytes(BOARD[offset:offset + 6])
        send_anonymous(node, req)
        before, t = heard[0], time.monotonic()
        while heard[0] == before and not got and time.monotonic() - t < 0.4:
            yield
    handle.remove()
    yield got[0] if got else 0


def address(coordinator, pod):
    for got in ask_for_address(pod, 10):
        coordinator.spin(0.01)
        pod.spin(0.01)
        if got is not None:
            return got


def test_bus(tmp):
    status, addresses = os.path.join(tmp, "rtc"), os.path.join(tmp, "a.sqlite")
    coordinator, sender = can_pods.start(BUS, addresses, status)
    pod = dronecan.make_node(BUS)
    first = address(coordinator, pod)
    check("a pod that asks gets an address", 1 <= first <= 125, first)

    pod.node_id = first
    times = []
    pod.add_handler(dronecan.dronecan.protocol.GlobalTime,
                    lambda e: times.append((time.monotonic(), e.message.timestamp.usec)))
    at = time.monotonic()
    with open(status, "w") as f:
        json.dump(doc(boot_id=can_pods.boot_id(), as_of_mono_s=at), f)
    while time.monotonic() - at < 1.2:
        coordinator.spin(0.01)
        pod.spin(0.01)
        sender.poll()
    check("the pod hears the pulse's second once", [u for _, u in times] == [1798838552 * 10**6], times)
    check("0.4 to 0.7 s after the pulse", times and 0.4 <= times[0][0] - at < 0.7, times)
    coordinator.close()
    pod.close()

    coordinator, _ = can_pods.start(BUS, addresses, status)
    pod = dronecan.make_node(BUS)
    again = address(coordinator, pod)
    check("the same board gets the same address after a restart", again == first, (first, again))
    coordinator.close()
    pod.close()


if __name__ == "__main__":
    test_named_pulse()
    with tempfile.TemporaryDirectory() as tmp:
        test_time_sender(tmp)
        test_bus(tmp)
    if failures:
        raise SystemExit(f"{failures} failed")
    print("test_can_pods: all passed")
