#!/usr/bin/env python3
"""Make the IMX708 register partition for p4-imx708-bench from Raspberry Pi's Linux driver.

The register values are not in this repository. This script fetches the Pi kernel's
drivers/media/i2c/imx708.c at a pinned commit, checks it is the file it was written against,
and turns the full-resolution bring-up sequence of imx708_start_streaming into a partition
image of register writes. Flash it at 0x3F0000, the regs partition in partitions.csv:

    python3 make_regs.py regs.bin
    esptool --chip esp32p4 -p COM4 write-flash 0x3F0000 regs.bin

or give it a copy of the file instead of fetching: make_regs.py --driver imx708.c regs.bin.

The sequence, as imx708_start_streaming writes it for the 4608x2592 mode:
mode_common_regs; the PDAF gains (pdaf_gains[0] repeated over 54 bytes from 0x7b10, then
pdaf_gains[1] from 0x7c00), only if 0x7b10 reads 0x40; mode_4608x2592_regs; link_450Mhz_regs;
the quad-Bayer correction (0xC429 = qbc_adjust, 0xC428 = 0x00 to enable it). The firmware
sets the V4L2 controls the driver applies after that (frame length, exposure, gains, test
pattern) itself, and starts streaming.

The image, little-endian: b"P4IMXREG", version (uint32, 1), record count (uint32), CRC-32
of the records (uint32, zlib's), the source (64 bytes, NUL-padded), then the records, 8 bytes
each: register address (uint16), value (uint8), op (uint8), argument (uint16), zero (uint16).
Op 0 writes the value; op 1 reads the register and skips the next <argument> records unless
it reads the value.
"""

import argparse
import hashlib
import re
import struct
import sys
import urllib.request
import zlib

COMMIT = "fefecb86ee4660ce19924b2d36c61c8e5a9e883e"  # raspberrypi/linux rpi-6.12.y
PATH = "drivers/media/i2c/imx708.c"
SHA256 = "dd9ceb892adea22015fe6a90bf6631ef4197b5a0c51257181e7bd5256b7d3d1c"
URL = f"https://raw.githubusercontent.com/raspberrypi/linux/{COMMIT}/{PATH}"
# Tables and their entry counts at COMMIT: a different count means a different file.
TABLES = {"mode_common_regs": 48, "mode_4608x2592_regs": 90, "link_450Mhz_regs": 2}

OP_WRITE, OP_SKIP_UNLESS_EQ = 0, 1
PDAF_L, PDAF_R, PDAF_BYTES, PDAF_PRESENT = 0x7B10, 0x7C00, 54, 0x40
LPF_INTENSITY, LPF_INTENSITY_EN, LPF_ENABLED = 0xC429, 0xC428, 0x00


def table(src: str, name: str) -> list[tuple[int, int]]:
    m = re.search(rf"static const struct imx708_reg {name}\[\] = \{{(.*?)\n\}};", src, re.S)
    if not m:
        sys.exit(f"{PATH}: no table {name}")
    regs = [(int(a, 16), int(v, 16)) for a, v in re.findall(r"\{\s*(0x[0-9a-fA-F]+)\s*,\s*(0x[0-9a-fA-F]+)\s*\}", m.group(1))]
    if len(regs) != TABLES[name]:
        sys.exit(f"{PATH}: {name} has {len(regs)} entries, expected {TABLES[name]}")
    return regs


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--driver", help="a local copy of imx708.c, instead of fetching it")
    ap.add_argument("out", help="the partition image to write")
    args = ap.parse_args()

    if args.driver:
        raw = open(args.driver, "rb").read()
    else:
        with urllib.request.urlopen(URL, timeout=30) as r:
            raw = r.read()
    digest = hashlib.sha256(raw).hexdigest()
    if digest != SHA256:
        sys.exit(f"{PATH}: sha256 {digest}, expected {SHA256} (raspberrypi/linux {COMMIT})")
    src = raw.decode()

    m = re.search(r"static const u8 pdaf_gains\[2\]\[9\] = \{\s*\{([^}]*)\},\s*\{([^}]*)\}", src)
    if not m:
        sys.exit(f"{PATH}: no pdaf_gains")
    gains = [[int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]+", row)] for row in m.groups()]
    if [len(g) for g in gains] != [9, 9]:
        sys.exit(f"{PATH}: pdaf_gains is not 2x9")
    m = re.search(r"static int qbc_adjust = (\d+);", src)
    if not m:
        sys.exit(f"{PATH}: no qbc_adjust default")
    qbc = int(m.group(1))

    recs: list[tuple[int, int, int, int]] = []
    recs += [(a, v, OP_WRITE, 0) for a, v in table(src, "mode_common_regs")]
    pdaf = [(PDAF_L + i, gains[0][i % 9], OP_WRITE, 0) for i in range(PDAF_BYTES)]
    pdaf += [(PDAF_R + i, gains[1][i % 9], OP_WRITE, 0) for i in range(PDAF_BYTES)]
    recs.append((PDAF_L, PDAF_PRESENT, OP_SKIP_UNLESS_EQ, len(pdaf)))
    recs += pdaf
    recs += [(a, v, OP_WRITE, 0) for a, v in table(src, "mode_4608x2592_regs")]
    recs += [(a, v, OP_WRITE, 0) for a, v in table(src, "link_450Mhz_regs")]
    if qbc > 0:
        recs += [(LPF_INTENSITY, qbc, OP_WRITE, 0), (LPF_INTENSITY_EN, LPF_ENABLED, OP_WRITE, 0)]

    body = b"".join(struct.pack("<HBBHH", a, v, op, arg, 0) for a, v, op, arg in recs)
    source = f"raspberrypi/linux@{COMMIT[:12]} {PATH}".encode()
    head = b"P4IMXREG" + struct.pack("<III", 1, len(recs), zlib.crc32(body)) + source.ljust(64, b"\0")
    with open(args.out, "wb") as f:
        f.write(head + body)
    print(f"{args.out}: {len(recs)} records from {source.decode()}")


if __name__ == "__main__":
    main()
