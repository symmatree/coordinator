#!/usr/bin/env python3
"""Take the frame p4-imx708-bench sends over the console out of a capture of it.

    python3 get_frame.py console.log frame.raw10

The frame is between a "P4FRAME BEGIN ..." line (width, height, first row, rows, format, bytes, crc32) and
"P4FRAME END", as base64 lines. Writes the RAW10 bytes as sent (CSI-2 packing: four pixels'
high bytes, then their low two bits) and checks the length and CRC-32.
"""

import base64
import re
import sys
import zlib


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit("usage: get_frame.py <console.log> <out.raw10>")
    text = open(sys.argv[1], "rb").read().decode("ascii", "replace")
    m = re.search(r"P4FRAME BEGIN width=(\d+) height=(\d+) first_row=(\d+) rows=(\d+) format=(\w+) bytes=(\d+) crc32=([0-9a-f]{8})\r?\n(.*?)P4FRAME END", text, re.S)
    if not m:
        sys.exit(f"{sys.argv[1]}: no complete P4FRAME block")
    w, h, r0, nr, fmt, n, crc = int(m[1]), int(m[2]), int(m[3]), int(m[4]), m[5], int(m[6]), int(m[7], 16)
    lines = [ln.strip() for ln in m[8].splitlines() if re.fullmatch(r"[A-Za-z0-9+/=]+", ln.strip())]
    data = b"".join(base64.b64decode(ln) for ln in lines)
    if len(data) != n or zlib.crc32(data) != crc:
        sys.exit(f"{sys.argv[1]}: got {len(data)} bytes, crc32 {zlib.crc32(data):08x}; expected {n}, {crc:08x}")
    open(sys.argv[2], "wb").write(data)
    print(f"{sys.argv[2]}: rows {r0}-{r0 + nr - 1} of {w}x{h} {fmt}, {n} bytes, crc32 {crc:08x}")


if __name__ == "__main__":
    main()
