#!/usr/bin/env python3
"""Run one bench experiment on the P4 and keep everything about it (experiments.md).

    bench_run.py <run name> --ci-run 51831586967 --component p4-campod-bench \\
        --image p4-campod-bench-rev-lt3-rollover.bin --seconds 720 \\
        --until 'summary (done; repeat 1' --fetch run/log.txt --fetch run-1/log.txt

Takes the image from a build-firmware run, flashes it through the coordinator's USB, records the
console from reset, fetches files the firmware serves, and writes it all to
<dest>/<YYYYMMDD>-<run name>/ with run.json saying what it was. A run directory is never reused.
--resets N resets N times and records each console, for a question about starting up.

What the bench was is copied from boards.json into run.json: --board picks the entry, and --set
card="..." changes one part of it for this run. --from-run <directory> takes the image an earlier run
kept, in place of --ci-run and --image; CI's own copies expire.
"""

import argparse
import datetime
import hashlib
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import urllib.request

HOST = "pi@coordinator.local.symmatree.com"
SSH = ["-i", str(pathlib.Path.home() / ".ssh/OnePKey"), "-o", "IdentitiesOnly=yes",
       "-o", "ConnectTimeout=15", "-o", "ServerAliveInterval=15"]
BOARDS = pathlib.Path(__file__).with_name("boards.json")
ESPTOOL = "5.7.0"
REMOTE = "/tmp/p4-bench-run"

# Resets the P4 and prints its console, each line with the seconds since the reset.
RECORDER = '''
import serial, sys, time
port, seconds, until = sys.argv[1], float(sys.argv[2]), sys.argv[3]
s = serial.Serial(port, 115200, timeout=0.05)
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
    p.add_argument("--seconds", type=float, required=True, help="longest console recording")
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
    subprocess.run(["ssh", *SSH, HOST, f"rm -rf {REMOTE} && mkdir {REMOTE} && cat > {REMOTE}/record.py"],
                   input=RECORDER, text=True, check=True)
    try:
        subprocess.run(["scp", "-q", *SSH, str(d / "image.bin"), f"{HOST}:{REMOTE}/image.bin"], check=True)
        with open(d / "flash.log", "w") as log:
            subprocess.run(["ssh", *SSH, HOST, f"cd {REMOTE} && python3 -m venv venv && "
                            f"venv/bin/pip install -q esptool=={ESPTOOL} && venv/bin/esptool --chip esp32p4 "
                            f"-p {port} write-flash 0x0 image.bin"], stdout=log, stderr=log, check=True)
        for i in range(a.resets):
            name = "console.log" if a.resets == 1 else f"console-{i:03d}.log"
            with open(d / name, "w") as log:
                subprocess.run(["ssh", *SSH, HOST, f"cd {REMOTE} && venv/bin/python record.py {port} "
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
        subprocess.run(["ssh", *SSH, HOST, f"rm -rf {REMOTE}"], check=False)
        record["finished"] = now()
        save()
    print(d)


if __name__ == "__main__":
    main()
