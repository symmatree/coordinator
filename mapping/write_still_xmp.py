"""Write the XMP attributes `flight_priors.py` put in `stills-meta.json` into JPEG stills, in place.

Each still gets one APP1 XMP segment (an `rdf:Description` carrying the attributes) after its Exif
APP1, or after SOI when it has none; the image data and Exif are not touched. ODM finds XMP by the
`<x:xmpmeta` bytes and reads the attributes as `@prefix:Name` (`opendm/photo.py`). A still that
already has XMP is an error: this is meant for fresh copies.

Runs with the standard library only, so the ODM step can run it in ODM's image (the `flight`
WorkflowTemplate copies it into the run directory beside `stills-meta.json`).

usage: python3 write_still_xmp.py <stills-meta.json> <images dir>
"""

from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

NAMESPACES = {"drone-dji": "http://www.dji.com/drone-dji/1.0/"}
XMP_ID = b"http://ns.adobe.com/xap/1.0/\x00"


def xmp_segment(attrs: dict[str, object]) -> bytes:
    """An APP1 XMP segment with one rdf:Description carrying `attrs` ("prefix:Name": value)."""
    prefixes = sorted({k.split(":", 1)[0] for k in attrs})
    unknown = [p for p in prefixes if p not in NAMESPACES]
    assert not unknown, f"no namespace for {unknown}"
    ns = " ".join(f'xmlns:{p}="{NAMESPACES[p]}"' for p in prefixes)
    values = " ".join(f'{k}="{v}"' for k, v in attrs.items())
    xmp = (f'<x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">'
           f'<rdf:Description rdf:about="" {ns} {values}/></rdf:RDF></x:xmpmeta>').encode()
    body = XMP_ID + xmp
    return b"\xff\xe1" + struct.pack(">H", len(body) + 2) + body


def with_xmp(jpeg: bytes, attrs: dict[str, object]) -> bytes:
    """`jpeg` with the XMP segment inserted after its Exif APP1 (or SOI)."""
    assert jpeg[:2] == b"\xff\xd8", "not a JPEG"
    assert b"<x:xmpmeta" not in jpeg, "already has XMP"
    # walk the header segments (each FF xx + 2-byte length) to the end of the Exif APP1, if any
    at, i = 2, 2
    while i + 4 <= len(jpeg) and jpeg[i] == 0xFF and jpeg[i + 1] not in (0xD9, 0xDA):
        end = i + 2 + struct.unpack(">H", jpeg[i + 2:i + 4])[0]
        if jpeg[i + 1] == 0xE1 and jpeg[i + 4:i + 8] == b"Exif":
            at = end
            break
        i = end
    return jpeg[:at] + xmp_segment(attrs) + jpeg[at:]


def main() -> None:
    meta = json.loads(Path(sys.argv[1]).read_text())["stills"]
    images = Path(sys.argv[2])
    n = 0
    for name, m in sorted(meta.items()):
        f = images / name
        if not f.exists() or not m.get("xmp"):
            continue
        f.write_bytes(with_xmp(f.read_bytes(), m["xmp"]))
        n += 1
    print(f"XMP written to {n} of {len(meta)} stills")


if __name__ == "__main__":
    main()
