#!/usr/bin/env python3
"""Where the card's extra work falls, by how much has been written (claim 2 in experiments.md).

    stall_schedule.py <directory> [...]     one pod's recording in each, all its files

A write's extra time is what it took beyond the run's median for frames within 20% of its size. Extra of over
0.1 s in frames no more than 3 apart is one piece of work, however it was split.
"""

import mmap
import pathlib
import re
import statistics as st
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "p4-jpeg-bench"))
from split_stream import Stream  # noqa: E402


def main() -> None:
    for d in map(pathlib.Path, sys.argv[1:]):
        log, size = "", {}
        for p in d.glob("*.p4s"):
            with p.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
                s = Stream(data)
                log += b"".join(s.log).decode(errors="replace")
                size.update({c["frame"]: c["bytes"] / 1e6 for c in s.commits if c["status"] == "good"})
        writes = sorted((int(m[1]), float(m[2]) / 1000)
                        for m in re.finditer(r"written frame=(\d+) write_ms=(\S+)", log) if int(m[1]) in size)
        total, work = 0.0, []
        for frame, took in writes:
            total += size[frame]
            usual = st.median(t for f, t in writes if abs(size[f] - size[frame]) <= 0.2 * size[frame])
            if took - usual > 0.1:
                if work and frame - work[-1]["to"] <= 3:
                    work[-1]["to"], work[-1]["extra"] = frame, work[-1]["extra"] + took - usual
                else:
                    work.append({"at": total, "from": frame, "to": frame, "extra": took - usual})
        print(f"{d.name}: {len(writes)} frames, {total:.0f} MB, {sum(w['extra'] for w in work):.1f} s extra in all")
        for w in work:
            if w["extra"] > 0.5:
                print(f"  at {w['at']:5.0f} MB: {w['extra']:.1f} s over frames {w['from']}-{w['to']}")


if __name__ == "__main__":
    main()
