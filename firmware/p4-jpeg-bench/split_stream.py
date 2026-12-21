#!/usr/bin/env python3
"""Split a p4-jpeg-bench stream (a .p4s file) into one JPEG per plane.

The layout is in README.md, "The stream format". Each plane becomes
<out_dir>/<stem>_<frame>_<plane>.jpg, the frame zero-padded to three digits and the plane
one of R, Gr, Gb, B:

    python3 split_stream.py a.p4s out/

Log records (P4LG), if any, are written out in order as <out_dir>/<stem>_log.txt.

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


def write_log(out: pathlib.Path, src: pathlib.Path, log: list[bytes]) -> None:
    """Write the stream's log records, in order, as <stem>_log.txt."""
    if log:
        (out / f"{src.stem}_log.txt").write_bytes(b"".join(log))
        print(f"{src}: {len(log)} log records to {out / (src.stem + '_log.txt')}")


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
    log_seq = 0  # the next log record's sequence number
    log: list[bytes] = []
    written = 0
    while pos + HEADER <= len(data):
        magic = data[pos : pos + 4]
        if magic == b"P4EN":
            (frames,) = struct.unpack_from("<I", data, pos + 4)
            write_log(out, src, log)
            print(f"{src}: end record, {frames} frames; wrote {written} planes to {out}")
            if frames * len(PLANES) != written:
                sys.exit(f"{src}: the end record says {frames} frames, but {written} planes were read")
            return
        if magic == b"P4LG":
            seq, length = struct.unpack_from("<II", data, pos + 4)
            if seq != log_seq or pos + HEADER + length > len(data):
                break
            log.append(bytes(data[pos + HEADER : pos + HEADER + length]))
            log_seq += 1
            pos += (HEADER + length + SECTOR - 1) // SECTOR * SECTOR
            continue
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

    write_log(out, src, log)
    print(
        f"warning: {src}: no end record; stopped at byte {pos}, before frame {expect[0]} "
        f"plane {PLANES[expect[1]]}; wrote {written} planes to {out}",
        file=sys.stderr,
    )


if __name__ == "__main__":
    main()
