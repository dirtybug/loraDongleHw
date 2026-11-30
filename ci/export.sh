#!/usr/bin/env bash
set -euo pipefail
SCH=KiCad/LoRa_DualBand.kicad_sch
PCB=KiCad/LoRa_DualBand.kicad_pcb
mkdir -p output/pdf output/checks
kicad-cli version > output/checks/version.txt
test -f "$SCH" && test -f "$PCB"
failed=0
python3 ci/check_libraries.py > output/checks/libraries.txt || failed=1
kicad-cli sch export pdf -o output/pdf/schematic.pdf "$SCH" || failed=1
kicad-cli pcb export pdf --layers F.Fab,F.Silkscreen,Edge.Cuts -o output/pdf/pcb-top.pdf "$PCB" || failed=1
kicad-cli pcb export pdf --layers B.Cu,B.Silkscreen,Edge.Cuts -o output/pdf/pcb-bottom.pdf "$PCB" || failed=1
kicad-cli pcb export pdf --layers F.Cu,In1.Cu,In2.Cu,B.Cu,Edge.Cuts,F.Silkscreen --mode-multipage -o output/pdf/pcb-layers.pdf "$PCB" || failed=1
python3 ci/bom_pdf.py || failed=1
zip -j output/pdfs.zip output/pdf/*.pdf || failed=1
kicad-cli sch erc --severity-error --exit-code-violations -o output/checks/erc.txt "$SCH" || failed=1
kicad-cli pcb drc --severity-error --schematic-parity --exit-code-violations -o output/checks/drc.txt "$PCB" || failed=1
if [[ ! -f Manufacturing/APPROVED ]] || ! grep -q '(footprint ' "$PCB" || ! grep -q '(segment ' "$PCB"; then
  echo "DRAFT ONLY: fabrication blocked; no approved routed native design." | tee output/checks/status.txt
  exit "$failed"
fi
if [[ "$failed" != 0 ]]; then exit 1; fi
# Production is intentionally disabled until revision-specific approval and variant BOM/CPL validation are implemented.
echo "Production release gate not implemented." | tee output/checks/status.txt
exit 1
