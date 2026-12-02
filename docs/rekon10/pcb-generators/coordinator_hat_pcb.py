"""Write a starting .kicad_pcb: HAT outline, mounting holes, the Pi header in place, and every
other footprint with its nets, parked beside the board for layout. Run with KiCad's python.

Usage: coordinator_hat_pcb.py <netlist .net> <out .kicad_pcb>
"""
import re
import sys

import pcbnew

net_txt = open(sys.argv[1]).read()
out = sys.argv[2]

# reference -> symbol uuid, footprint id, value
comps = {}
for block in re.split(r"\n\t\t\(comp\b", net_txt)[1:]:
    ref = re.search(r'\(ref "([^"]+)"\)', block).group(1)
    fp = re.search(r'\(footprint "([^"]*)"\)', block)
    val = re.search(r'\(value "([^"]*)"\)', block).group(1)
    tstamp = re.search(r'\(tstamps "([^"]+)"\)', block)
    if fp and fp.group(1):
        comps[ref] = (fp.group(1), val, tstamp.group(1) if tstamp else None)

pinnet = {}
for block in re.split(r"\n\t\t\(net\b", net_txt)[1:]:
    name = re.search(r'\(name "([^"]*)"\)', block).group(1)
    for r, pn in re.findall(r'\(ref "([^"]+)"\)\s*\(pin "([^"]+)"\)', block):
        pinnet[(r, pn)] = name

board = pcbnew.BOARD()
board.SetCopperLayerCount(2)
mm = pcbnew.FromMM

W, H = 65.0, 56.5
edge = pcbnew.PCB_SHAPE(board)
edge.SetShape(pcbnew.SHAPE_T_RECT)
edge.SetStart(pcbnew.VECTOR2I(mm(0), mm(0)))
edge.SetEnd(pcbnew.VECTOR2I(mm(W), mm(H)))
edge.SetLayer(pcbnew.Edge_Cuts)
edge.SetWidth(mm(0.1))
board.Add(edge)

nets = {}


def net(name):
    if name not in nets:
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        nets[name] = n
    return nets[name]


def load(fpid):
    lib, name = fpid.split(":", 1)
    return pcbnew.FootprintLoad(f"/usr/share/kicad/footprints/{lib}.pretty", name)


# Pi 4 mounting holes and header: holes 3.5 mm in from each edge (58 x 49 centres); header rows
# straddle the top hole line, centred between the holes, pin 2 toward the board edge.
holes = [(3.5, 3.5), (61.5, 3.5), (3.5, 52.5), (61.5, 52.5)]
placed = {}
for i, (x, y) in enumerate(holes):
    fp = load("MountingHole:MountingHole_2.7mm_M2.5")
    fp.SetReference(f"H{i+1}")
    fp.Reference().SetVisible(False)
    fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    board.Add(fp)
    placed[f"H{i+1}"] = True

park_x, park_y, col_w, row_h, per_row = W + 15, 0.0, 26.0, 20.0, 6
k = 0
for ref, (fpid, val, uuid) in sorted(comps.items(), key=lambda c: (c[0][0], int(re.sub(r"\D", "", c[0]) or 0))):
    if ref in placed:
        continue
    fp = load(fpid)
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
    if ref == "J5":
        # The socket body sits on the underside, so from above its pads must match the Pi's own
        # header: pin 1 inner row at the left, pin 2 beside it toward the board edge, pin 3 to
        # its right. Flip to the bottom and pick the rotation that gives that.
        board.Add(fp)
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        for deg in (0, 90, 180, 270):
            fp.SetOrientationDegrees(deg)
            pp = {p.GetNumber(): p.GetPosition() for p in fp.Pads()}
            d2, d3 = pp["2"] - pp["1"], pp["3"] - pp["1"]
            if d2.y < 0 and abs(d2.x) < 10 and d3.x > 0 and abs(d3.y) < 10:
                break
        else:
            raise SystemExit("no orientation matches the Pi header")
        p1 = [p for p in fp.Pads() if p.GetNumber() == "1"][0].GetPosition()
        fp.Move(pcbnew.VECTOR2I(mm(32.5 - 9.5 * 2.54) - p1.x, mm(3.5 + 1.27) - p1.y))
        continue
    fp.SetPosition(pcbnew.VECTOR2I(mm(park_x + (k % per_row) * col_w), mm(park_y + (k // per_row) * row_h)))
    board.Add(fp)
    k += 1

pcbnew.SaveBoard(out, board)
j5 = [f for f in board.GetFootprints() if f.GetReference() == "J5"][0]
pads = {p.GetNumber(): p.GetPosition() for p in j5.Pads()}
print("footprints", len(board.GetFootprints()), "nets", len(nets))
for n in ("1", "2", "39", "40"):
    print("J5 pad", n, round(pcbnew.ToMM(pads[n].x), 2), round(pcbnew.ToMM(pads[n].y), 2))
