#!/usr/bin/env python3
"""The card's stalls in rollover runs, with and without a reservation running (experiments.md, topic 3).

    stalls.py <run directory> [...]

A stall is a run of frames whose writes took over 1 s, no more than 3 frames apart. Its size is what
those frames took beyond the run's median write.
"""

import pathlib
import re
import statistics as st
import sys

W = re.compile(r"t=(\d+) written frame=(\d+) write_ms=(\S+) ring_mb=(\S+) reserving=(\d)")


def main() -> None:
    every = {0: [], 1: []}
    for d in map(pathlib.Path, sys.argv[1:]):
        w = sorted((int(m[2]), float(m[3]), int(m[5])) for p in d.glob("run*_log.txt")
                   for m in W.finditer(p.read_text(errors="replace")))
        median, stalls = st.median(ms for _, ms, _ in w), []
        for frame, ms, reserving in w:
            if ms <= 1000:
                continue
            if stalls and frame - stalls[-1][-1][0] <= 3:
                stalls[-1].append((frame, ms, reserving))
            else:
                stalls.append([(frame, ms, reserving)])
        gaps = [b[0][0] - a[0][0] for a, b in zip(stalls, stalls[1:])]
        for s in stalls:
            every[max(r for _, _, r in s)].append(sum(ms - median for _, ms, _ in s) / 1000)
        print(f"{d.name}: {len(w)} frames, {len(stalls)} stalls, {st.median(gaps):.0f} frames apart "
              f"(middle half {st.quantiles(gaps)[0]:.0f}-{st.quantiles(gaps)[2]:.0f})")
    for r, name in ((0, "no reservation"), (1, "during a reservation")):
        v = sorted(every[r])
        if v:
            print(f"{name}: {len(v)} stalls, extra s: median {st.median(v):.1f}, largest {v[-1]:.1f}; "
                  f"last five {[round(x, 1) for x in v[-5:]]}")


if __name__ == "__main__":
    main()
