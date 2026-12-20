#!/usr/bin/env python3
"""Make the test mosaic for p4-jpeg-bench from a 4608x2592 campod still.

Samples the still's RGB into an RGGB Bayer mosaic, 8 bits a pixel (R at even row and even
column, B at odd row and odd column, G elsewhere), behind a 16-byte header: b"P4MOSAIC",
then width and height as little-endian uint32. Flash the output at 0x400000, the mosaic
partition in partitions.csv:

    python3 make_mosaic.py campod-se_00000199.jpg mosaic.bin
    esptool --chip esp32p4 -p COM4 write-flash 0x400000 mosaic.bin

A still is already demosaiced, smoothed and JPEG-compressed, so its planes compress better
than the sensor's raw output would; sizes from it are a lower bound.
"""

import struct
import sys

import numpy as np
from PIL import Image

WIDTH, HEIGHT = 4608, 2592


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit("usage: make_mosaic.py <still.jpg> <mosaic.bin>")
    rgb = np.asarray(Image.open(sys.argv[1]).convert("RGB"))
    if rgb.shape[:2] != (HEIGHT, WIDTH):
        sys.exit(f"expected a {WIDTH}x{HEIGHT} still, got {rgb.shape[1]}x{rgb.shape[0]}")
    mosaic = np.empty((HEIGHT, WIDTH), dtype=np.uint8)
    mosaic[0::2, 0::2] = rgb[0::2, 0::2, 0]
    mosaic[0::2, 1::2] = rgb[0::2, 1::2, 1]
    mosaic[1::2, 0::2] = rgb[1::2, 0::2, 1]
    mosaic[1::2, 1::2] = rgb[1::2, 1::2, 2]
    with open(sys.argv[2], "wb") as out:
        out.write(b"P4MOSAIC" + struct.pack("<II", WIDTH, HEIGHT))
        out.write(mosaic.tobytes())


if __name__ == "__main__":
    main()
