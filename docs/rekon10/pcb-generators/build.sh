#!/usr/bin/env bash
# Regenerate a board's schematic and starting PCB from its netlist module, then run ERC.
# Usage: build.sh coordinator-hat | campod-header
# Overwrites <board>/<board>.kicad_sch and .kicad_pcb. Needs KiCad 10 (kicad-cli, and the
# pcbnew module in the system python) and kiutils.
set -euo pipefail
board=$1
here=$(cd "$(dirname "$0")" && pwd)
out=$here/../$board
mod=${board//-/_}
py=/usr/bin/python3 # the python KiCad's pcbnew module is installed for
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$py" "$here/gen_sch.py" "$here/$mod.py" "$out/$board.kicad_sch"
kicad-cli sch export netlist -o "$tmp/$board.net" "$out/$board.kicad_sch"
"$py" "$here/${mod}_pcb.py" "$tmp/$board.net" "$out/$board.kicad_pcb"
kicad-cli sch erc --exit-code-violations -o "$tmp/erc.rpt" "$out/$board.kicad_sch"
