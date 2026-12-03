# PCB generators

Scripts that write the KiCad schematics and starting boards for
[coordinator-hat/](../coordinator-hat/README.md), [campod-header/](../campod-header/README.md) and
[fc-breakout/](../fc-breakout/README.md).
Each board's parts, footprints and pin-to-net maps are a Python netlist module here; the
schematic and board in the board's directory are generated from it.

| file | what it is |
|---|---|
| `coordinator_hat.py`, `campod_header.py`, `fc_breakout.py` | the netlist modules: one `part()` per component, with its symbol, footprint, value and pin-to-net map. `dnp=True` marks a footprint that is not fitted |
| `gen_sch.py` | writes `<board>.kicad_sch` from a netlist module with kiutils: each symbol in a grid with a net label on every pin, a no-connect flag on every unlisted pin. Writes the HAT's `hat.kicad_sym` (the DS3234) when a part uses it |
| `coordinator_hat_pcb.py`, `campod_header_pcb.py`, `fc_breakout_pcb.py` | write `<board>.kicad_pcb` from the netlist KiCad exports, every footprint with its nets: for the HAT and the header board an outline and the 40-pin header in place (the HAT's other parts parked beside the board, the header board's edge connectors placed); for the FC breakout, no outline and every part in rows |
| `build.sh <board>` | runs the chain -- schematic, `kicad-cli` netlist export, board -- and then ERC, failing on any violation |

`build.sh` overwrites the board's `.kicad_sch` and `.kicad_pcb`, so a placement or route done in
KiCad is lost on a rerun. It needs KiCad 10 (`kicad-cli`, and `pcbnew` in the system Python,
`/usr/bin/python3`) and kiutils.

The order lists are `bom-mouser.csv` in each board's directory: Mouser part numbers, order
quantity, per-board count and references.
The cable-side rows (housings, crimp contacts and terminals) are ordered well beyond one cable
per socket, for remade crimps, spare pigtails made up when a connection or part is suspect,
and adapters for test harnesses.
