#!/usr/bin/env python3
"""Split a p4-jpeg-bench stream (a .p4s file) into one JPEG per plane.

The layout is in README.md, "The stream format". Each plane becomes
<out_dir>/<stem>_<frame>_<plane>.jpg, the frame zero-padded to three digits and the plane
one of R, Gr, Gb, B:

    python3 split_stream.py a.p4s out/

Reading stops at the end record. A stream that has none (the run was cut short) is read up
to the first header that is not the next plane in order, with a warning: the preallocated
space past the last plane written can hold an earlier run's planes, headers and all.
"""

import mmap
import pathlib
import struct
import sys

SECTOR = 512
HEADER = 128
PLANES = ("R", "Gr", "Gb", "B")


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit("usage: split_stream.py <stream.p4s> <out_dir>")
    src = pathlib.Path(sys.argv[1])
    out = pathlib.Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    with src.open("rb") as f:
        # Mapped, not read: a stream is preallocated to its run's full size, gigabytes.
        data = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)

    pos = 0
    expect = (0, 0)  # the next (frame, plane) in order
    written = 0
    while pos + HEADER <= len(data):
        magic = data[pos : pos + 4]
        if magic == b"P4EN":
            (frames,) = struct.unpack_from("<I", data, pos + 4)
            print(f"{src}: end record, {frames} frames; wrote {written} planes to {out}")
            if frames * len(PLANES) != written:
                sys.exit(f"{src}: the end record says {frames} frames, but {written} planes were read")
            return
        frame, plane, length = struct.unpack_from("<III", data, pos + 4)
        if magic != b"P4PL" or (frame, plane) != expect or pos + HEADER + length > len(data):
            break
        jpeg = data[pos + HEADER : pos + HEADER + length]
        if jpeg[:2] != b"\xff\xd8":
            sys.exit(f"{src}: frame {frame} plane {PLANES[plane]} at byte {pos} is not a JPEG")
        (out / f"{src.stem}_{frame:03d}_{PLANES[plane]}.jpg").write_bytes(jpeg)
        written += 1
        expect = (frame, plane + 1) if plane + 1 < len(PLANES) else (frame + 1, 0)
        pos += (HEADER + length + SECTOR - 1) // SECTOR * SECTOR

    print(
        f"warning: {src}: no end record; stopped at byte {pos}, before frame {expect[0]} "
        f"plane {PLANES[expect[1]]}; wrote {written} planes to {out}",
        file=sys.stderr,
    )


if __name__ == "__main__":
    main()
