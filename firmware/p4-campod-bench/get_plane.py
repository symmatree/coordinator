#!/usr/bin/env python3
"""Fetch planes of the last run over the P4's USB console, once the run is done (README.md).

    get_plane.py <port> <out_dir> 000_Gr.jpg [239_Gr.jpg ...]
"""

import base64
import pathlib
import sys
import time
import zlib

import serial


def fetch(port: serial.Serial, name: str) -> bytes:
    """Ask for one plane and return its bytes, checked against the length and CRC sent."""
    port.write(f"get {name}\n".encode())
    size, data, deadline = None, bytearray(), time.time() + 60
    while time.time() < deadline:
        line = port.readline().decode("ascii", "replace").strip()
        if line.startswith("P4FILE NONE"):
            sys.exit(f"{name}: not in the stream")
        if line.startswith("P4FILE BEGIN"):
            size = int(line.split()[3])
        elif line.startswith("P4FILE END"):
            if len(data) != size or zlib.crc32(data) != int(line.split()[2], 16):
                sys.exit(f"{name}: got {len(data)} of {size} bytes, or the CRC differs")
            return bytes(data)
        elif size is not None and line:
            data += base64.b64decode(line)
    sys.exit(f"{name}: timed out")


def main() -> None:
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    out = pathlib.Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    with serial.Serial(sys.argv[1], 115200, timeout=1) as port:
        for name in sys.argv[3:]:
            (out / name).write_bytes(fetch(port, name))
            print(out / name)


if __name__ == "__main__":
    main()
