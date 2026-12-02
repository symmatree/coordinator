"""Starting .kicad_pcb for the FC breakout board: every footprint with its nets, in rows by
kind (whip pads, sockets, the rest). No outline; the board's size and shape are not set.
Run with KiCad's python.

Usage: fc_breakout_pcb.py <netlist .net> <out .kicad_pcb>
"""
import re
import sys

import pcbnew

net_txt = open(sys.argv[1]).read()
out = sys.argv[2]
comps = {}
for block in re.split(r"\n\t\t\(comp\b", net_txt)[1:]:
    ref = re.search(r'\(ref "([^"]+)"\)', block).group(1)
    fp = re.search(r'\(footprint "([^"]*)"\)', block)
    val = re.search(r'\(value "([^"]*)"\)', block).group(1)
    ts = re.search(r'\(tstamps "([^"]+)"\)', block)
    if fp and fp.group(1):
        comps[ref] = (fp.group(1), val, ts.group(1) if ts else None)
pinnet = {}
for block in re.split(r"\n\t\t\(net\b", net_txt)[1:]:
    n = re.search(r'\(name "([^"]*)"\)', block).group(1)
    for r, pn in re.findall(r'\(ref "([^"]+)"\)\s*\(pin "([^"]+)"\)', block):
        pinnet[(r, pn)] = n

board = pcbnew.BOARD()
board.SetCopperLayerCount(2)
mm = pcbnew.FromMM
nets = {}


def net(n):
    if n not in nets:
        nets[n] = pcbnew.NETINFO_ITEM(board, n)
        board.Add(nets[n])
    return nets[n]


# row y and column pitch for each kind, keyed by reference prefix
rows = {"W": (0.0, 4.0), "J": (15.0, 16.0), "U": (35.0, 6.0), "C": (35.0, 6.0)}
count = {"W": 0, "J": 0, "UC": 0}
for ref, (fpid, val, uuid) in sorted(comps.items(), key=lambda c: (c[0][0], int(re.sub(r"\D", "", c[0])))):
    lib, name = fpid.split(":", 1)
    fp = pcbnew.FootprintLoad(f"/usr/share/kicad/footprints/{lib}.pretty", name)
    if fp is None:
        raise SystemExit(f"footprint not found: {fpid}")
    fp.SetReference(ref)
    fp.SetValue(val)
    fp.SetFPIDAsString(fpid)
    if uuid:
        fp.SetPath(pcbnew.KIID_PATH(f"/{uuid}"))
    for pad in fp.Pads():
        n = pinnet.get((ref, pad.GetNumber()))
        if n and not n.startswith("unconnected"):
            pad.SetNet(net(n))
    kind = "UC" if ref[0] in "UC" else ref[0]
    y, dx = rows[ref[0]]
    fp.SetPosition(pcbnew.VECTOR2I(mm(count[kind] * dx), mm(y)))
    count[kind] += 1
    board.Add(fp)
pcbnew.SaveBoard(out, board)
print("footprints", len(board.GetFootprints()), "nets", len(nets))
