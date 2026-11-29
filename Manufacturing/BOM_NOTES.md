# Draft only
The CSV is a preliminary PCBWay-format sourcing list, not a complete schematic-derived assembly BOM. Do not order from it. Missing passives, decoupling, clocks, EEPROM, isolation links, test points, ESD, RF module MPNs and footprints must be resolved. Refdes must match final schematic and placement file. Basic/Full columns are planning flags, not finalized variants. SJ1 bypass must never be closed with populated power mux.

The current KiCad schematic and PCB use the Full variant. Fit the auxiliary USB-C and power mux components. Leave SJ1 open.

## Fabrication & Impedance Control Notes (PCBWay)
- **Stackup:** 4-layer `1.6 mm` FR-4, ENIG finish, **7628 prepreg (`0.21 mm`, $\varepsilon_r \approx 4.5$)** between `F.Cu–In1.Cu` and `In2.Cu–B.Cu`, `1 oz` outer (`0.035 mm`) / `0.5 oz` inner (`0.0175 mm`), `1.065 mm` core. Confirm controlled impedance (`50 Ω` single-ended RF on `F.Cu` @ `0.38 mm`; `90 Ω` differential USB HS on `F.Cu` @ `0.255 mm` / `0.15 mm` gap) with PCBWay before final Gerber release.
- **SMA Edge-Launch Connectors (`J2`, `J3` — Amphenol `132289`):** Signal and ground pads intentionally extend flush (`0 mm`) to the left/right board edges (`x = 50.0 mm`, `x = 150.0 mm`). Documented as a targeted DRC exception (`SMA_EdgeLaunch_J2_J3` in `KiCad/LoRa_DualBand.kicad_dru`); instruct PCBWay **not** to pull back copper on `J2`/`J3` edge-launch pads.
- **Fiducials (`FID1`, `FID2`, `FID3`):** PCB-only optical alignment marks (`board_only`, excluded from BOM and PnP).

