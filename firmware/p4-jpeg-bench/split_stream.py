#!/usr/bin/env python3
"""Split a stream (a .p4s file) into one JPEG per plane.

The layout is in README.md, "The stream format". Each plane becomes
<out_dir>/<stem>_<frame>_<plane>.jpg, the frame zero-padded to three digits and the plane
one of R, Gr, Gb, B:

    python3 split_stream.py a.p4s out/

Log records (P4LG), if any, are written out in order as <out_dir>/<stem>_log.txt.

In a stream with commits (P4CM) a frame is its planes and a commit that says good. Only those are
written out. <stem>_frames.csv has a row for every commit entry, the frames lost or overwritten
included, and one marked unconfirmed for planes with no commit, as a power cut leaves.

Reading stops at the end record. A stream that has none (the run was cut short) is read up
to the first record that does not belong to it, with a warning: the preallocated
space past the last plane written can hold an earlier run's planes, headers and all.
"""

import csv
import mmap
import pathlib
import struct
import sys
import zlib

SECTOR = 512
HEADER = 128
PLANES = ("R", "Gr", "Gb", "B")
STATUS = {1: "good", 2: "overwritten", 3: "never split", 4: "not written"}
ENTRY = struct.Struct("<4If4IIqI12x")
NONE = 0xFFFFFFFF


class Stream:
    """The records of one file, in order, up to its end record or the first that isn't its own."""

    def __init__(self, data) -> None:
        self.planes: dict[int, dict[int, tuple[int, int]]] = {}  # frame -> plane -> offset, length
        self.commits: list[dict] = []
        self.has_commits = False
        self.log: list[bytes] = []
        self.end_frames: int | None = None
        run, seq, pos = 0, None, 0
        frame, plane = -1, 0
        while pos + HEADER <= len(data):
            magic, a, b, c, d = struct.unpack_from("<4s4I", data, pos)
            if magic == b"P4EN":
                self.end_frames = a
                break
            if magic == b"P4LG":
                run = run or c
                if (seq is not None and a != seq) or c != run or pos + HEADER + b > len(data):
                    break
                self.log.append(bytes(data[pos + HEADER : pos + HEADER + b]))
                seq, size = a + 1, HEADER + b
            elif magic == b"P4CM":
                run = run or a
                entries = bytes(data[pos + 64 : pos + SECTOR])
                if a != run or b * ENTRY.size > len(entries) or zlib.crc32(entries) != c:
                    break
                self.has_commits = True
                for i in range(b):
                    st, fr, sensor, pulse, err, *lens, exposure, end, second = ENTRY.unpack_from(entries, i * ENTRY.size)
                    self.commits.append({"status": STATUS.get(st, str(st)), "frame": None if fr == NONE else fr,
                                         "sensor_frame": sensor, "pulse": None if pulse == NONE else pulse,
                                         "second": second or None,
                                         "err_us": round(err, 2), "end_us": end, "exposure_lines": exposure,
                                         "bytes": sum(lens)})
                size = SECTOR
            elif magic == b"P4PL":
                if d != run or pos + HEADER + c > len(data):
                    break
                if not ((a, b) == (frame, plane) or (b == 0 and a >= frame)):
                    break
                if data[pos + HEADER : pos + HEADER + 2] != b"\xff\xd8":
                    sys.exit(f"frame {a} plane {PLANES[b]} at byte {pos} is not a JPEG")
                self.planes.setdefault(a, {})[b] = (pos + HEADER, c)
                frame, plane = (a, b + 1) if b + 1 < len(PLANES) else (a + 1, 0)
                size = HEADER + c
            else:
                break
            pos += (size + SECTOR - 1) // SECTOR * SECTOR
        self.stopped = pos


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit("usage: split_stream.py <stream.p4s> <out_dir>")
    src, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    with src.open("rb") as f:
        # Mapped, not read: a stream is preallocated to its run's full size, gigabytes.
        data = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    s = Stream(data)
    whole = {f for f, p in s.planes.items() if len(p) == len(PLANES)}
    good = whole
    if s.has_commits:
        said = {c["frame"]: c["status"] for c in s.commits if c["frame"] is not None}
        good = {f for f, st in said.items() if st == "good"}
        if good - whole:
            sys.exit(f"{src}: committed as good but not all there: {sorted(good - whole)}")
        rows = s.commits + [{"status": "unconfirmed", "frame": f} for f in sorted(set(s.planes) - set(said))]
        with (out / f"{src.stem}_frames.csv").open("w", newline="") as f:
            w = csv.DictWriter(f, ["status", "frame", "sensor_frame", "pulse", "second", "err_us", "end_us",
                                   "exposure_lines", "bytes"])
            w.writeheader()
            w.writerows(rows)
    for frame in sorted(good):
        for plane, (at, n) in s.planes[frame].items():
            (out / f"{src.stem}_{frame:03d}_{PLANES[plane]}.jpg").write_bytes(data[at : at + n])
    if s.log:
        (out / f"{src.stem}_log.txt").write_bytes(b"".join(s.log))
    print(f"{src}: {len(good)} frames written to {out}; {len(s.commits)} commit entries, "
          f"{len(s.log)} log records")
    if s.end_frames is None:
        print(f"warning: {src}: no end record; stopped at byte {s.stopped}", file=sys.stderr)
    elif s.end_frames != len(good):
        sys.exit(f"{src}: the end record says {s.end_frames} frames, but {len(good)} were read")


if __name__ == "__main__":
    main()
