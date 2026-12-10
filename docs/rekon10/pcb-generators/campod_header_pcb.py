"""Starting .kicad_pcb for the campod header board: an outline over the Zero's 40-pin header,
the header holes in place, and the three connectors along the edge toward the Zero's ports,
facing out. Run with KiCad's python.

Usage: campod_header_pcb.py <netlist .net> <out .kicad_pcb>
"""
import re
import sys

import pcbnew

net_txt = open(sys.argv[1]).read()
out = sys.argv[2]
comps, DNP = {}, set()
for block in re.split(r"\n\t\t\(comp\b", net_txt)[1:]:
    ref = re.search(r'\(ref "([^"]+)"\)', block).group(1)
    fp = re.search(r'\(footprint "([^"]*)"\)', block)
    val = re.search(r'\(value "([^"]*)"\)', block).group(1)
    ts = re.search(r'\(tstamps "([^"]+)"\)', block)
    if fp and fp.group(1):
        comps[ref] = (fp.group(1), val, ts.group(1) if ts else None)
    if re.search(r'\(name "dnp"\)', block):
        DNP.add(ref)
pinnet = {}
for block in re.split(r"\n\t\t\(net\b", net_txt)[1:]:
    n = re.search(r'\(name "([^"]*)"\)', block).group(1)
    for r, pn in re.findall(r'\(ref "([^"]+)"\)\s*\(pin "([^"]+)"\)', block):
        pinnet[(r, pn)] = n

board = pcbnew.BOARD()
board.SetCopperLayerCount(2)
mm = pcbnew.FromMM
# Zero coordinates: header centred between the top mounting holes (3.5 mm in), rows straddling
# the hole line. The board runs the Zero's full 65 mm length, so it covers the two mounting holes
# on the header edge, and reaches 21 mm toward the port edge (Zero is 30).
X0, X1, Y0, Y1 = 0.0, 65.0, 0.0, 21.0
edge = pcbnew.PCB_SHAPE(board)
edge.SetShape(pcbnew.SHAPE_T_RECT)
edge.SetStart(pcbnew.VECTOR2I(mm(X0), mm(Y0)))
edge.SetEnd(pcbnew.VECTOR2I(mm(X1), mm(Y1)))
edge.SetLayer(pcbnew.Edge_Cuts)
edge.SetWidth(mm(0.1))
board.Add(edge)
for i, (x, y) in enumerate([(3.5, 3.5), (61.5, 3.5)]):
    hole = pcbnew.FootprintLoad("/usr/share/kicad/footprints/MountingHole.pretty", "MountingHole_2.7mm_M2.5")
    hole.SetReference(f"H{i+1}")
    hole.Reference().SetVisible(False)
    hole.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    board.Add(hole)
nets = {}


def net(n):
    if n not in nets:
        nets[n] = pcbnew.NETINFO_ITEM(board, n)
        board.Add(nets[n])
    return nets[n]


def load(fpid):
    lib, nm = fpid.split(":", 1)
    return pcbnew.FootprintLoad(f"/usr/share/kicad/footprints/{lib}.pretty", nm)


def face_down(fp):
    """Rotate a side-entry connector so its opening faces +y (toward the Zero's ports)."""
    for deg in (0, 90, 180, 270):
        fp.SetOrientationDegrees(deg)
        sig = [p.GetPosition() for p in fp.Pads() if p.GetNumber() not in ("", "MP")]
        bb = fp.GetCourtyard(pcbnew.F_CrtYd).BBox() if hasattr(fp, "GetCourtyard") else fp.GetBoundingBox()
        cy = (bb.GetTop() + bb.GetBottom()) / 2
        sy = sum(p.y for p in sig) / len(sig)
        cx = (bb.GetLeft() + bb.GetRight()) / 2
        sx = sum(p.x for p in sig) / len(sig)
        if cy - sy > abs(cx - sx):
            return
    raise SystemExit(f"could not orient {fp.GetReference()}")


# x of each edge connector; the vertical GH sockets J5/J6 sit just inboard of side-entry J3/J4.
edge_top, later = {}, []
slots = {"J3": 15.0, "J4": 31.0, "J1": 53.0}
inboard = {"J5": "J3", "J6": "J4"}
k = 0
for ref, (fpid, val, uuid) in sorted(comps.items()):
    fp = load(fpid)
    fp.SetReference(ref)
    fp.SetValue(val)
    fp.SetFPIDAsString(fpid)
    if uuid:
        fp.SetPath(pcbnew.KIID_PATH(f"/{uuid}"))
    for pad in fp.Pads():
        n = pinnet.get((ref, pad.GetNumber()))
        if n and not n.startswith("unconnected"):
            pad.SetNet(net(n))
    board.Add(fp)
    if ref == "J2":
        for deg in (0, 90, 180, 270):
            fp.SetOrientationDegrees(deg)
            pp = {p.GetNumber(): p.GetPosition() for p in fp.Pads()}
            d2, d3 = pp["2"] - pp["1"], pp["3"] - pp["1"]
            if d2.y < 0 and abs(d2.x) < 10 and d3.x > 0 and abs(d3.y) < 10:
                break
        p1 = [p for p in fp.Pads() if p.GetNumber() == "1"][0].GetPosition()
        fp.Move(pcbnew.VECTOR2I(mm(32.5 - 9.5 * 2.54) - p1.x, mm(3.5 + 1.27) - p1.y))
    elif ref in slots:
        face_down(fp)
        fp.SetPosition(pcbnew.VECTOR2I(mm(slots[ref]), mm(15.0)))
        bb = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        fp.Move(pcbnew.VECTOR2I(0, mm(Y1) - bb.GetBottom()))
        edge_top[ref] = fp.GetCourtyard(pcbnew.F_CrtYd).BBox().GetTop()
    elif ref in inboard:
        later.append(fp)
    else:
        fp.SetPosition(pcbnew.VECTOR2I(mm(X1 + 8 + (k % 3) * 8), mm(5 + (k // 3) * 8)))
        k += 1
for fp in later:
    # signal pads toward the header, like the side-entry part in front of it; courtyards touching
    ref = fp.GetReference()
    for deg in (0, 90, 180, 270):
        fp.SetOrientationDegrees(deg)
        sig = [p.GetPosition().y for p in fp.Pads() if p.GetNumber() != "MP"]
        mp = [p.GetPosition().y for p in fp.Pads() if p.GetNumber() == "MP"]
        if max(sig) < min(mp):
            break
    fp.SetPosition(pcbnew.VECTOR2I(mm(slots[inboard[ref]]), mm(5.0)))
    bb = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
    fp.Move(pcbnew.VECTOR2I(0, edge_top[inboard[ref]] - bb.GetBottom()))
for fp in board.GetFootprints():
    if fp.GetReference() in DNP:
        fp.SetDNP(True)
pcbnew.SaveBoard(out, board)
for f in board.GetFootprints():
    bb = f.GetBoundingBox(False)
    print(f.GetReference(), f.GetLayerName(), round(f.GetOrientationDegrees()),
          [round(pcbnew.ToMM(v), 1) for v in (bb.GetLeft(), bb.GetTop(), bb.GetRight(), bb.GetBottom())])
