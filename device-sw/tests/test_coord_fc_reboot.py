#!/usr/bin/env python3
"""Hardware-free test for coord-fc-reboot.

A scripted link plays the FC's side: it takes the COMMAND_LONG and answers with a
COMMAND_ACK, or does not answer.

    python3 device-sw/tests/test_coord_fc_reboot.py
"""
import importlib.machinery
import importlib.util
import io
import json
import os
import sys
from contextlib import redirect_stderr
from pathlib import Path

os.environ.setdefault("MAVLINK20", "1")

_path = Path(__file__).resolve().parent.parent / "cli" / "coord-fc-reboot"
spec = importlib.util.spec_from_loader(
    "coord_fc_reboot", importlib.machinery.SourceFileLoader("coord_fc_reboot", str(_path)))
fr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fr)

ok = True


def check(label, cond, detail=""):
    global ok
    print(("ok   " if cond else "FAIL ") + label + (f"  {detail}" if detail else ""))
    if not cond:
        ok = False


class Msg:
    def __init__(self, kind, **fields):
        self._kind = kind
        self.__dict__.update(fields)

    def get_type(self):
        return self._kind


class FakeLink:
    """The FC's side: records what was sent and answers from `replies`."""

    def __init__(self, replies):
        self.replies = list(replies)
        self.sent = []
        self.mav = self

    def command_long_send(self, *args):
        self.sent.append(args)

    def recv_match(self, type=None, blocking=False, timeout=None):
        return self.replies.pop(0) if self.replies else None


def run(replies, ack_s=0.2):
    link = FakeLink(replies)
    err = io.StringIO()
    with redirect_stderr(err):
        rc = fr.reboot(link, ack_s=ack_s)
    return rc, link, [json.loads(ln) for ln in err.getvalue().splitlines() if ln.strip()]


# Accepted: the reboot went to the FC, param1 1, and the ACK is what is reported.
rc, link, lines = run([Msg("COMMAND_ACK", command=246, result=0)])
check("an accepted reboot exits 0", rc == 0, f"rc={rc}")
check("sent once, to the FC, as MAV_CMD_PREFLIGHT_REBOOT_SHUTDOWN with param1 1",
      link.sent == [(1, 1, 246, 0, 1, 0, 0, 0, 0, 0, 0)], str(link.sent))
check("and the ACK is reported", lines == [{"event": "ack", "command": 246, "result": 0}], str(lines))

# Refused (Copter refuses while armed): reported with the FC's result, exit 1.
rc, link, lines = run([Msg("COMMAND_ACK", command=246, result=4)])
check("a refused reboot exits 1", rc == 1, f"rc={rc}")
check("with the FC's result", lines == [{"event": "ack", "command": 246, "result": 4}], str(lines))

# An ACK for another command is not the answer.
rc, link, lines = run([Msg("COMMAND_ACK", command=400, result=0),
                       Msg("COMMAND_ACK", command=246, result=0)])
check("another command's ACK is passed over", rc == 0 and lines[-1]["command"] == 246, str(lines))

# No answer: exit 2, said so.
rc, link, lines = run([])
check("no answer exits 2", rc == 2, f"rc={rc}")
check("and says so", lines == [{"event": "no-reply", "command": 246}], str(lines))

print("PASS" if ok else "FAILED")
sys.exit(0 if ok else 1)
