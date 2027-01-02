#!/usr/bin/env python3
"""Is every frame of a marked run accounted for, and is each saved one the frame it says it is?

    check_commits.py <run directory>       one pod's recording, every frame painted (claim 1 in experiments.md)

The sensor paints frame n a flat colour, 200 + 40 (n' % 16) in 10 bits, n' the frame number some fixed
count of frames earlier: the colour is written after a frame ends and takes that long to show. The first
two frames come before any colour and are left out. One offset has to fit every saved frame, and every plane of a frame has to be the one colour throughout.
"""

import collections
import io
import mmap
import pathlib
import re
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "p4-jpeg-bench"))
from split_stream import Stream  # noqa: E402


def main() -> None:
    d = pathlib.Path(sys.argv[1])
    parts = sorted(d.glob("*run*.p4s"), key=lambda p: int((re.findall(r"run-(\d+)", p.name) or [0])[0]))
    commits, seen, bad = [], [], []
    for part in parts:
        with part.open("rb") as f:
            data = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        s = Stream(data)
        print(f"{part.name}: {len(s.planes)} frames with planes, {len(s.commits)} commits, "
              f"end record {s.end_frames}")
        commits += s.commits
        for c in s.commits:
            planes = s.planes.get(c["frame"], {})
            levels = [np.asarray(Image.open(io.BytesIO(data[at : at + n]))) for at, n in planes.values()]
            c["steps"] = [(float(np.median(p)) - 50) / 10 for p in levels]
            c["mixed"] = any(np.ptp(np.percentile(p, (0.5, 99.5))) > 6 for p in levels)
            if c["status"] == "good" and (len(planes) != 4 or c["mixed"] or np.ptp(c["steps"]) > 0.3):
                bad.append(c)
    numbers = collections.Counter(c["sensor_frame"] for c in commits)
    top = max(numbers)
    print("by status:", dict(collections.Counter(c["status"] for c in commits)))
    print(f"sensor frames 1-{top}: {sum(n not in numbers for n in range(1, top + 1))} without an entry, "
          f"{sum(v > 1 for v in numbers.values())} with more than one")
    pulses = [(c["sensor_frame"], c["pulse"]) for c in commits if c["pulse"] is not None]
    print("pulse less sensor frame:", dict(collections.Counter(p - n for n, p in pulses)))
    good = [c for c in commits if c["status"] == "good" and c["sensor_frame"] > 2]
    seen = collections.Counter(round(np.mean(c["steps"]) - c["sensor_frame"]) % 16 for c in good)
    print("colour less label, mod 16, over the good frames:", dict(seen))
    print(f"good frames that are not one colour throughout: {len(bad)}")
    void = [c for c in commits if c["status"] == "overwritten"]
    print(f"overwritten frames whose saved planes are mixed or differ: "
          f"{sum(c['mixed'] or (len(c['steps']) > 1 and np.ptp(c['steps']) > 0.3) for c in void)} of {len(void)}")


if __name__ == "__main__":
    main()
