#!/usr/bin/env python3
"""Run one bench experiment on the P4 and keep everything about it (experiments.md).

    bench_run.py <run name> --ci-run 51863699238 --component p4-campod-bench \\
        --image p4-campod-bench-rev-lt3.bin --steps rollover.json

Takes the image from a build-firmware run and writes everything about the run to
<dest>/<YYYYMMDD>-<run name>/, with run.json saying what it was. A run directory is never reused.

--steps is a list for pod_bus.py: the settings, starts and stops, sent over CAN from the coordinator.
{run} in it stands for the run directory's name. If the pod isn't running this image already it is
sent it over CAN, or flashed over USB with --usb or if it isn't on the bus. A new image is on trial for its
first minute (../p4-campod-bench/main/firmware.hpp), and the steps wait for it to be kept. what it says on the bus is kept in bus.jsonl, and its console. The
recordings the steps started are fetched after, unless --leave, and deleted from the card once they
are here whole.

Without --steps, for an image that isn't on the bus: it is flashed and its console recorded from reset for
--seconds, or --resets times, and --fetch names files to get.

What the bench was is copied from boards.json into run.json: --board picks the entry, and --set
card="..." changes one part of it for this run. --from-run <directory> takes the image an earlier run
kept, in place of --ci-run and --image; CI's own copies expire.
"""

import argparse
import contextlib
import datetime
import hashlib
import json
import mmap
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

HOST = "pi@coordinator.local.symmatree.com"
SSH = ["-i", str(pathlib.Path.home() / ".ssh/OnePKey"), "-o", "IdentitiesOnly=yes",
       "-o", "ConnectTimeout=15", "-o", "ServerAliveInterval=15"]
BOARDS = pathlib.Path(__file__).with_name("boards.json")
ESPTOOL = "5.7.0"
DRONECAN = "1.0.27"
REMOTE = "/tmp/p4-bench-run"

# Resets the P4, unless given a fourth argument, and prints its console, each line with the seconds since.
RECORDER = '''
import serial, sys, time
port, seconds, until = sys.argv[1], float(sys.argv[2]), sys.argv[3]
s = serial.Serial(port, 115200, timeout=0.05)
if len(sys.argv) < 5:
    s.dtr = False; s.rts = True; time.sleep(0.2); s.reset_input_buffer(); s.rts = False
t0 = time.time(); buf = b""
while time.time() - t0 < seconds:
    try:
        buf += s.read(4096)
    except (serial.SerialException, OSError) as e:
        print("[port: %s]" % e, flush=True); break
    while b"\\n" in buf:
        line, buf = buf.split(b"\\n", 1)
        line = line.decode("utf-8", "replace").rstrip()
        print("%9.3f %s" % (time.time() - t0, line), flush=True)
        if until and until in line:
            sys.exit()
'''


def sha256(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def now() -> str:
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds")


def whole(path: pathlib.Path) -> bool:
    """Is a recording here to its end record, and does it read?"""
    sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "p4-jpeg-bench"))
    from split_stream import Stream
    with path.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        s = Stream(data)
        return s.end_frames == sum(c["status"] == "good" for c in s.commits)


def out(*cmd: str) -> str:
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout.strip()


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("name")
    p.add_argument("--ci-run", type=int, help="the build-firmware run the image is from")
    p.add_argument("--component")
    p.add_argument("--image", help="the image's file name in that artifact")
    p.add_argument("--from-run", type=pathlib.Path, help="an earlier run's directory, for its image")
    p.add_argument("--board", default="p4-a", help="an entry in boards.json")
    p.add_argument("--set", action="append", default=[], metavar="KEY=VALUE")
    p.add_argument("--steps", type=pathlib.Path)
    p.add_argument("--put", action="append", default=[], metavar="NAME=IMAGE",
                   help="a merged image whose app the steps can send as an update")
    p.add_argument("--usb", action="store_true", help="flash over USB")
    p.add_argument("--leave", action="store_true", help="leave the recordings on the card")
    p.add_argument("--seconds", type=float, default=60, help="longest console recording")
    p.add_argument("--until", default="", help="stop recording at a line holding this")
    p.add_argument("--resets", type=int, default=1)
    p.add_argument("--fetch", action="append", default=[], help="a path under p4cap/ to fetch after")
    p.add_argument("--note", default="", help="what was different about the bench")
    p.add_argument("--dest", type=pathlib.Path, default=pathlib.Path.home() / "datasets/p4-bench")
    a = p.parse_args()

    if not a.from_run and not (a.ci_run and a.component and a.image):
        p.error("give --from-run, or --ci-run, --component and --image")
    bench = json.loads(BOARDS.read_text())[a.board]
    for item in a.set:
        key, value = item.split("=", 1)
        if key not in bench:
            p.error(f"{key} is not in boards.json's entry")
        bench[key] = value
    port, http = bench["port"], bench["http"]

    d = a.dest / f"{datetime.datetime.now(datetime.timezone.utc):%Y%m%d}-{a.name}"
    d.mkdir(parents=True)
    if a.from_run:
        earlier = json.loads((a.from_run / "run.json").read_text())
        (d / "image.bin").write_bytes((a.from_run / "image.bin").read_bytes())
        source = {k: earlier.get(k) for k in ("firmware", "image", "commit", "branch", "ci_run")}
        source["from_run"] = a.from_run.name
    else:
        with tempfile.TemporaryDirectory() as t:
            out("gh", "run", "download", str(a.ci_run), "-n", f"{a.component}-firmware", "-D", t)
            (d / "image.bin").write_bytes((pathlib.Path(t) / a.image).read_bytes())
        ci = json.loads(out("gh", "run", "view", str(a.ci_run), "--json", "headSha,headBranch"))
        source = {"firmware": f"firmware/{a.component}", "image": a.image, "commit": ci["headSha"],
                  "branch": ci["headBranch"], "ci_run": a.ci_run}
    record = {
        "name": d.name, "started": now(), "finished": None, "bench": {"id": a.board, **bench},
        **source, "image_sha256": sha256(d / "image.bin"), "command": sys.argv[1:],
        "runner_commit": out("git", "rev-parse", "HEAD"),
        "runner_dirty": bool(out("git", "status", "--porcelain", "--", str(pathlib.Path(__file__).parent))),
        "note": a.note,
    }

    def save() -> None:
        record["files"] = {str(f.relative_to(d)): sha256(f) for f in sorted(d.rglob("*"))
                           if f.is_file() and f.name != "run.json"}
        (d / "run.json").write_text(json.dumps(record, indent=1) + "\n")

    save()
    here = pathlib.Path(__file__).parent
    subprocess.run(["ssh", *SSH, HOST, f"rm -rf {REMOTE} && mkdir {REMOTE} && cat > {REMOTE}/record.py"],
                   input=RECORDER, text=True, check=True)
    remote = f"cd {REMOTE} && "

    def flash() -> None:
        subprocess.run(["scp", "-q", *SSH, str(d / "image.bin"), f"{HOST}:{REMOTE}/image.bin"], check=True)
        with open(d / "flash.log", "w") as log:
            subprocess.run(["ssh", *SSH, HOST, f"{remote}venv/bin/esptool --chip esp32p4 -p {port} "
                            "write-flash 0x0 image.bin"], stdout=log, stderr=log, check=True)

    def bus(steps: dict, to: pathlib.Path) -> list[dict]:
        subprocess.run(["ssh", *SSH, HOST, f"cat > {REMOTE}/steps.json"], input=json.dumps(steps), text=True,
                       check=True)
        with open(to, "w") as log:
            subprocess.run(["ssh", *SSH, HOST, f"{remote}venv/bin/python pod_bus.py can0 dsdl steps.json"],
                           stdout=log, stderr=log, check=False)
        lines = to.read_text().splitlines()
        return [json.loads(line) for line in lines if line.startswith("{")]

    try:
        subprocess.run(["ssh", *SSH, HOST, f"{remote}python3 -m venv venv && venv/bin/pip install -q "
                        f"esptool=={ESPTOOL} dronecan=={DRONECAN}"], check=True)
        if a.steps:
            steps = json.loads(a.steps.read_text().replace("{run}", d.name))
            (d / "steps.json").write_text(json.dumps(steps, indent=1) + "\n")
            subprocess.run(["scp", "-q", "-r", *SSH, str(here / "pod_bus.py"),
                            str(here.parent.parent / "containers/pod-model/dsdl"), f"{HOST}:{REMOTE}/"], check=True)
            subprocess.run(["ssh", *SSH, HOST, f"sudo slcand -o -c -s5 {bench['can_port']} can0 && sleep 1 && "
                            "sudo ip link set can0 up"], check=True)
            for name, image in (x.split("=", 1) for x in a.put):
                (d / name).write_bytes(pathlib.Path(image).read_bytes()[0x10000:])
                subprocess.run(["scp", "-q", *SSH, str(d / name), f"{HOST}:{REMOTE}/{name}"], check=True)
            # The image's own ID, as the pod gives it: the start of its ELF's SHA-256.
            app = (d / "image.bin").read_bytes()[0x10000 + 0x20 :]
            wanted = f"{int.from_bytes(app[0x90 : 0x98], 'little'):016x}"
            there = bus({"steps": [], "give_up": 10, "after": 0}, d / "bus-before.jsonl")
            on_it = [x["image"] for x in there if x["kind"] == "pod"]
            record["flashed"] = None if wanted in on_it else "usb" if a.usb or not on_it else "can"
            if record["flashed"] == "usb":
                flash()
                time.sleep(12)
            elif record["flashed"] == "can":
                (d / "app.bin").write_bytes((d / "image.bin").read_bytes()[0x10000:])
                subprocess.run(["scp", "-q", *SSH, str(d / "app.bin"), f"{HOST}:{REMOTE}/app.bin"], check=True)
                (d / "app.bin").unlink()
                began = time.time()
                bus({"steps": [{"at": 0, "update": "app.bin"}], "after": 600, "until_kept": wanted},
                    d / "bus-update.jsonl")
                record["update_s"] = round(time.time() - began)
            console = subprocess.Popen(["ssh", *SSH, HOST, f"{remote}timeout 86400 venv/bin/python record.py "
                                        f"{port} 86400 '' stay"], stdout=open(d / "console.log", "w"),
                                       stderr=subprocess.STDOUT)
            said = bus(steps, d / "bus.jsonl")
            subprocess.run(["ssh", *SSH, HOST, f"pkill -f {REMOTE}/venv/bin/python; pkill -f 'record.py {port}'"],
                           check=False)
            console.terminate()
            record["on_the_pod"] = sorted({x["image"] for x in said if x["kind"] == "pod"})
            record["as_asked"] = bool(said) and said[-1] == {**said[-1], "kind": "end", "ok": True} and \
                record["on_the_pod"] == [wanted]
            started = {x["recording"] for x in said if x["kind"] == "status" and x["recording"]}
            with contextlib.suppress(OSError):
                names = [x.split() for x in urllib.request.urlopen(http, timeout=30).read().decode().splitlines()]
            for name, _ in names if started else []:
                stem = name.removesuffix(".p4s")
                if name == stem or not any(stem == i or (stem.startswith(i + "-") and stem[len(i) + 1 :].isdigit())
                                           for i in started) or a.leave:
                    continue
                with urllib.request.urlopen(http + name, timeout=600) as r, open(d / name, "wb") as f:
                    shutil.copyfileobj(r, f, 1 << 20)
                if whole(d / name):
                    urllib.request.urlopen(urllib.request.Request(http + name, method="DELETE"), timeout=60).read()
                else:
                    record.setdefault("not_whole", []).append(name)
        else:
            flash()
            for i in range(a.resets):
                name = "console.log" if a.resets == 1 else f"console-{i:03d}.log"
                with open(d / name, "w") as log:
                    subprocess.run(["ssh", *SSH, HOST, f"{remote}venv/bin/python record.py {port} "
                                    f"{a.seconds} '{a.until}'"], stdout=log, stderr=log, check=True)
        for path in a.fetch:
            f = d / path.replace("/", "_")
            try:
                with urllib.request.urlopen(http + path, timeout=120) as r:
                    with f.open("wb") as w:
                        shutil.copyfileobj(r, w, 1 << 20)
            except OSError as e:
                record.setdefault("fetch_failed", {})[path] = str(e)
    finally:
        subprocess.run(["ssh", *SSH, HOST, f"sudo ip link set can0 down 2>/dev/null; sudo pkill -x slcand; "
                        f"rm -rf {REMOTE}"], check=False)
        record["finished"] = now()
        save()
    print(d)


if __name__ == "__main__":
    main()
