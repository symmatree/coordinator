"""Write a board's schematic from a netlist module's PARTS (kiutils), and the HAT's project
symbol library when the board uses it.

Usage: gen_sch.py <netlist module .py> <out .kicad_sch>
"""
import copy
import importlib.util
import sys
import uuid

from kiutils.items.common import Effects, Font, Justify, Position, Property
from kiutils.items.schitems import LocalLabel, NoConnect, SchematicSymbol, SymbolInstance
from kiutils.schematic import Schematic
from kiutils.symbol import SymbolLib

_spec = importlib.util.spec_from_file_location("netlist", sys.argv[1])
_mod = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_mod)
PARTS = _mod.PARTS

OUT = sys.argv[2]
SYMDIR = "/usr/share/kicad/symbols"

# DS3234, 20-pin SO, pin table from the Maxim datasheet ("Pin Description").
DS3234 = [("1", "~{CS}", "input", "L"), ("2", "NC", "passive", "L"), ("3", "32kHz", "output", "R"),
          ("4", "VCC", "power_in", "L"), ("5", "~{INT}/SQW", "open_collector", "R"),
          ("6", "~{RST}", "bidirectional", "R"), ("7", "NC", "passive", "L"),
          ("8", "NC", "passive", "L"), ("9", "NC", "passive", "L"), ("10", "NC", "passive", "L"),
          ("11", "NC", "passive", "L"), ("12", "NC", "passive", "L"), ("13", "NC", "passive", "L"),
          ("14", "NC", "passive", "L"), ("15", "GND", "power_in", "L"), ("16", "VBAT", "power_in", "L"),
          ("17", "DIN", "input", "R"), ("18", "SCLK", "input", "R"), ("19", "DOUT", "output", "R"),
          ("20", "SCLK", "input", "R")]


def ds3234_lib(path):
    left = [p for p in DS3234 if p[3] == "L"]
    right = [p for p in DS3234 if p[3] == "R"]
    h = max(len(left), len(right)) * 2.54
    top = h / 2
    pins = []
    for side, plist in (("L", left), ("R", right)):
        for i, (num, name, typ, _) in enumerate(plist):
            y = top - 2.54 * (i + 1) + 1.27
            x, ang = (-12.7, 0) if side == "L" else (12.7, 180)
            pins.append(f'(pin {typ} line (at {x} {y:.2f} {ang}) (length 2.54) '
                        f'(name "{name}" (effects (font (size 1.27 1.27)))) '
                        f'(number "{num}" (effects (font (size 1.27 1.27)))))')
    txt = f'''(kicad_symbol_lib (version 20211014) (generator coordinator_hat)
  (symbol "DS3234" (in_bom yes) (on_board yes)
    (property "Reference" "U" (id 0) (at 0 {top+2.54:.2f} 0) (effects (font (size 1.27 1.27))))
    (property "Value" "DS3234" (id 1) (at 0 {-top-2.54:.2f} 0) (effects (font (size 1.27 1.27))))
    (property "Footprint" "Package_SO:SOIC-20W_7.5x12.8mm_P1.27mm" (id 2) (at 0 0 0) (effects (font (size 1.27 1.27)) hide))
    (property "Datasheet" "https://www.analog.com/media/en/technical-documentation/data-sheets/DS3234.pdf" (id 3) (at 0 0 0) (effects (font (size 1.27 1.27)) hide))
    (symbol "DS3234_0_1" (rectangle (start -10.16 {top:.2f}) (end 10.16 {-top:.2f}) (stroke (width 0.254) (type default)) (fill (type background))))
    (symbol "DS3234_1_1" {" ".join(pins)})
  )
)
'''
    open(path, "w").write(txt)


if any(p["lib"] == "hat" for p in PARTS):
    ds3234_lib(OUT.rsplit("/", 1)[0] + "/hat.kicad_sym")

libs = {}


def libsym(lib, name):
    path = (OUT.rsplit("/", 1)[0] + "/hat.kicad_sym") if lib == "hat" else f"{SYMDIR}/{lib}.kicad_sym"
    if path not in libs:
        libs[path] = SymbolLib.from_file(path)
    s = [x for x in libs[path].symbols if x.entryName == name]
    if not s:
        raise SystemExit(f"no symbol {lib}:{name}")
    s = copy.deepcopy(s[0])
    s.libraryNickname = lib
    return s


sch = Schematic.create_new()
sch.paper.paperSize = "A2"
embedded = {}
COLS, X0, Y0, DX, DY = 8, 40.64, 40.64, 63.5, 58.42
placed = 0
for p in PARTS:
    if p["lib"] is None:
        continue
    key = f'{p["lib"]}:{p["sym"]}'
    s = libsym(p["lib"], p["sym"])
    if key not in embedded:
        embedded[key] = s
        sch.libSymbols.append(s)
    col, row = placed % COLS, placed // COLS
    placed += 1
    X, Yp = X0 + col * DX, Y0 + row * DY
    sym = SchematicSymbol()
    sym.libraryNickname, sym.entryName = p["lib"], p["sym"]
    sym.position = Position(X, Yp, 0)
    sym.unit = 1
    sym.inBom = sym.onBoard = bool(p["fp"])
    sym.dnp = p.get("dnp", False)
    sym.uuid = str(uuid.uuid4())
    sym.properties = [
        Property("Reference", p["ref"], 0, Position(X, Yp - 2.54, 0), Effects(Font(height=1.27, width=1.27))),
        Property("Value", p["value"], 1, Position(X, Yp + 2.54, 0), Effects(Font(height=1.27, width=1.27))),
        Property("Footprint", p["fp"], 2, Position(X, Yp, 0), Effects(Font(height=1.27, width=1.27), hide=True)),
        Property("Datasheet", "", 3, Position(X, Yp, 0), Effects(Font(height=1.27, width=1.27), hide=True)),
    ]
    pins = [pin for u in s.units for pin in u.pins]
    sym.pins = {pin.number: str(uuid.uuid4()) for pin in pins}
    sch.schematicSymbols.append(sym)
    sch.symbolInstances.append(SymbolInstance(path=f"/{sym.uuid}", reference=p["ref"], unit=1,
                                              value=p["value"], footprint=p["fp"]))
    seen = set()
    for pin in pins:
        px, py = X + pin.position.X, Yp - pin.position.Y
        if (px, py) in seen:
            continue  # stacked pins share one connection point
        seen.add((px, py))
        net = p["pins"].get(pin.number)
        if net is None:
            sch.noConnects.append(NoConnect(position=Position(px, py), uuid=str(uuid.uuid4())))
            continue
        ang = (pin.position.angle + 180) % 360
        just = Justify(horizontally="right") if ang in (180, 270) else Justify(horizontally="left")
        sch.labels.append(LocalLabel(text=net, position=Position(px, py, ang),
                                     effects=Effects(Font(height=1.0, width=1.0), justify=just),
                                     uuid=str(uuid.uuid4())))

sch.to_file(OUT)
print("parts", placed, "lib symbols", len(embedded))
