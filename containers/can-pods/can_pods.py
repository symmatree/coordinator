#!/usr/bin/env python3
"""The coordinator's end of the P4 pods' CAN bus: addresses, and the time.

What a pod is told and what it says is docs/pod-model.md. Nothing here is specific to a
pod: any DroneCAN node that asks gets an address.

    can_pods.py            run on CAN_PODS_BUS until killed
"""
from __future__ import annotations

import calendar
import json
import os
import signal
import sys
import time

import dronecan
from dronecan import uavcan

BUS = os.environ.get("CAN_PODS_BUS", "can0")
# DroneCAN's GUI tool takes 127 by default, and the address server hands out 1 to 125.
NODE_ID = 126
ADDRESSES_FILE = os.environ.get("CAN_PODS_ADDRESSES_FILE", "/data/addresses.sqlite")
# Written by `coord-rtc feed` just after every pulse: the second the chip read for it, and
# CLOCK_MONOTONIC when it was read.
RTC_STATUS_FILE = os.environ.get("CAN_PODS_RTC_STATUS_FILE", "/ipc/rtc_status")
# How long after the pulse the time goes out. A pod takes it as naming the last pulse it
# saw, so it has to arrive well clear of both that pulse and the next.
SEND_AFTER_S = 0.4
# Later than this it is not sent: the next pulse is too close.
SEND_BEFORE_S = 0.7
POLL_S = 0.02


def log(msg: str) -> None:
    print(f"can-pods: {msg}", flush=True)


def boot_id() -> str:
    with open("/proc/sys/kernel/random/boot_id") as f:
        return f.read().strip()


def named_pulse(doc: dict, boot: str) -> tuple[int, float] | None:
    """The second the last pulse began, and CLOCK_MONOTONIC just after it.

    None when the file does not name one: another boot's, no pulse, or a chip whose time is
    not to be trusted.
    """
    if doc.get("boot_id") != boot or not doc.get("edge") or doc.get("state") != "ok":
        return None
    second = calendar.timegm(time.strptime(doc["time"], "%Y-%m-%dT%H:%M:%S"))
    return second, doc["as_of_mono_s"]


class TimeSender:
    """Sends each pulse's second once, SEND_AFTER_S after the pulse."""

    def __init__(self, send, boot: str, path: str = RTC_STATUS_FILE, clock=time.monotonic):
        self.send, self.boot, self.path, self.clock = send, boot, path, clock
        self.sent_for = None
        self.sending = False

    def poll(self) -> None:
        try:
            with open(self.path) as f:
                pulse = named_pulse(json.load(f), self.boot)
        except FileNotFoundError:
            pulse = None
        if pulse is not None:
            second, at = pulse
            age = self.clock() - at
            if at != self.sent_for and SEND_AFTER_S <= age < SEND_BEFORE_S:
                self.send(second)
                self.sent_for = at
                self.say(True, second)
            fresh = age < 2.0
        else:
            fresh = False
        if not fresh:
            self.say(False, None)

    def say(self, sending: bool, second: int | None) -> None:
        if sending != self.sending:
            self.sending = sending
            log(f"sending the time, from {second}" if sending
                else "not sending the time: no pulse with a second from coord-rtc")


def report(event) -> None:
    """Which board has which address, and when one comes or goes."""
    entry = event.entry
    board = entry.info.hardware_version.unique_id.to_bytes().hex() if entry.info else "not known yet"
    name = str(entry.info.name) if entry.info else ""
    log(f"node {entry.node_id} {event.event_id}: board {board} {name}".rstrip())


def start(bus: str, addresses_file: str, rtc_status_file: str, **driver):
    info = uavcan.protocol.GetNodeInfo.Response()
    info.name = "rekon.coordinator"
    node = dronecan.make_node(bus, node_id=NODE_ID, node_info=info, **driver)
    node.mode = uavcan.protocol.NodeStatus().MODE_OPERATIONAL
    monitor = dronecan.app.node_monitor.NodeMonitor(node)
    monitor.add_update_handler(report)
    # On disk, so that a restart does not give a new pod an address another one holds.
    dronecan.app.dynamic_node_id.CentralizedServer(
        node, monitor, database_storage=addresses_file)

    def send_time(second: int) -> None:
        msg = dronecan.dronecan.protocol.GlobalTime()
        msg.timestamp.usec = second * 1_000_000
        node.broadcast(msg)

    return node, TimeSender(send_time, boot_id(), rtc_status_file)


def main() -> int:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    node, sender = start(BUS, ADDRESSES_FILE, RTC_STATUS_FILE)
    log(f"on {BUS} as node {NODE_ID}")
    sender.say(False, None)
    while True:
        node.spin(POLL_S)
        sender.poll()


if __name__ == "__main__":
    sys.exit(main())
