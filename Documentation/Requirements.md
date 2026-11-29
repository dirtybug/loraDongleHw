# R2 Hardware Requirements (`LoRa DualBand R2-DEV`)

- **Main MCU (`U2`):** `STM32G0B1RET6` (LQFP-64) with four independent USARTs (`USART1/2/3/5`) with hardware `RTS/CTS` and DMA, fifth UART (`LPUART2`) for debug logs, two independent SPI buses (`SPI1`, `SPI2`), `16 MHz` HSE crystal (`Y3`), and `PA14-BOOT0` pulled down via `R10` (shared with `SWCLK`).
- **USB-UART Bridge (`U1`):** `FT4232HL` (LQFP-64) with `12 MHz` crystal (`Y1`) and `93LC56BT-I/SN` EEPROM (`U12`): Channel A shared AT control, B 433 MHz data, C 868 MHz data, D selectable native mesh protocol.
- **Dual-Band LoRa Modules & RF Coexistence Protection:**
  - **433 MHz (`U3`):** `Ebyte E22-400M22S` (**SX1268**, +22 dBm, TCXO) → **`FL1` Mini-Circuits `LFCN-490+`** (LTCC LPF `8.5 W`, attenuates the 2nd harmonic at `866–868 MHz` by `~35–40 dB`) → `R_RF_A` (`0 Ω` 0402) → **`J2` SMA female 50 Ω (`Amphenol 132289`) on the TOP edge**.
  - **868 MHz (`U4`):** `Ebyte E22-900M22S` (**SX1262**, +22 dBm, TCXO) → **`FL2` `HFCN-740+`** (HPF `7 W`, `≥ 40 dB` rejection @ 433 MHz) + **`FL3` `LFCN-900+`** (LPF `10 W`, `≥ 30–35 dB` rejection @ 1736 MHz) forming a **bidirectional 7 W BPF (780–900 MHz)** → `R_RF_B` (`0 Ω` 0402) → **`J3` SMA female 50 Ω (`Amphenol 132289`) on the BOTTOM edge** (opposite sides of PCB for articulated 90° cross-polarized antennas).
  - **Controlled-Impedance RF Routing:** All RF traces on `F.Cu` over solid `In1.Cu` GND plane with `In2.Cu` RF GND shield and GND stitching via fence. Preliminary `0.35 mm` trace width **MUST** be recalculated for exact `50 Ω` CPWG against the final contracted PCBWay 4-layer stackup (prepreg thickness and `εr`) with Impedance Control enabled.
  - **Firmware RF Coexistence Manager (on `U2`):** Initial conservative policy: allow `RX/RX`, block concurrent `RX` during the other radio's `TX` (`TX/RX`, `RX/TX`), and block simultaneous `TX/TX` until laboratory antenna isolation (`S21`) and receiver desensitization are measured.
- **Form Factor & USB Interface:** `J1` USB-C male plug (`JAE DX07P024AJ1`) with extended narrow neck for phone cases (`82×35 mm` body + `8×9 mm` neck = `90×35 mm`, 4-layer `1.6 mm` ENIG), `D1` (`USBLC6-2SC6`) ESD, `D2` (`SMAJ5.0A`) TVS, and `U6` (`USB2422-I/MJ`) 2-port USB 2.0 Hi-Speed hub.
- **Onboard USB-to-SWD programmer:**
  - The second downstream port of U6 connects to U7 (FT232HL-REEL). Use the FT232H default USB identity 0403:6014 and select MPSSE from OpenOCD using tools/openocd/lora-ft232h-swd.cfg. The bridge uses no external EEPROM or application firmware.
  - J5 and host VBUS enable U9. U13 supervises the switched rail. U14 combines power-good with the host SWD request and drives the U8 isolator enable. Leave J5 open when using J4 with an external probe.
  - U11 provides a tri-state SWDIO output and the FT232H samples SWDIO separately. U15 provides an open-drain target reset. TP18/TP19 expose the target UART for bench access.
  - Validate USB enumeration, power-on and power-off isolation, SWD readback, reset, and flash programming on hardware before release.
- **Power Architecture, Variants & USB OTG Validation:**
  - `U5` (`TPS562201DDCR`, `4.5–17 V` in, `3.31 V / 2 A` sync buck, shielded `L1 = 3.3 µH` `IHLP1616ABER3R3M01`). Note: buck capability (`2 A`) does **not** mean a phone OTG host can supply `2 A` (typical OTG limit is `300–500 mA`, and `≤ 100 mA` pre-enumeration).
  - **Basic Variant (`SJ1` closed; `J6`, `U10`, `C1A`, `C1B` DNP):** Direct `VBUS` total capacitance `C21 (1 µF) + C24 (4.7 µF) + C25 (0.1 µF) = 5.8 µF` (`≤ 10 µF` USB 2.0 inrush limit).
  - **Full Variant (`SJ1` open; `J6` `TYPE-C-31-M-12`, `U10` `TPS2121RUXR`, `C1A/C1B` `2× 220 µF` fitted):** Priority power mux with `ILM ≈ 1.5 A`, `OVLO ≈ 5.9 V`, soft-start (`C20 = 22 nF`), reverse-current blocking, and `PWR_SRC_ST` sense to `U2`.
  - **Mandatory OTG Bench Validation:** Verify pre-enumeration current (`≤ 100 mA`), USB enumeration (`USB_PWREN_N` / `USB_SUSP` gating RF TX), inrush waveform, and peak TX consumption on smartphones for both Basic and Full variants.
- **DEV Isolation & Testability:** `0 Ω` series links on every subsystem power rail (`R_PWR_3V3/U6/U1/U2/U7`, `FB1/FB2`) and all 36 MCU digital lines (`R101..R118`, `R121..R129`, `R131..R139`), plus `TP1..TP19` and `FID1..FID3`. Zero stubs on USB HS or RF lines.
- **Software & Release Policy:** Firmware (Keil RTX5) and Android app belong to separate repositories. Shared control commands explicitly identify target radio (`433`/`868`/`ALL`); no debug text on binary ports. Original conceptual reference: `https://github.com/Ropixon/AT-LoRa-USB-Dongle`. No fabrication approval until final manual PCB routing completion, PCBWay stackup impedance check, `kicad-cli` ERC/DRC = 0, and variant BOM/CPL review.

## Enlarged placement draft and radio power control

The top assembly placement draft uses a 14 × 9 mm USB-C neck and a 7 mm lower service extension for the labeled probe pads and UART links. The power and radio links have functional silkscreen labels. Verify connector insertion and clearance with the intended phone case before fabrication. The existing routed board predates this placement and power revision.

| Radio | Enable GPIO | Enable signal | Switch | Switched rail |
| --- | --- | --- | --- | --- |
| 433 MHz | STM32 PB12, pin 32 | `RF433_EN` | U16 / TPS22918 | `3V3_RF433` |
| 868 MHz | STM32 PB15, pin 35 | `RF868_EN` | U17 / TPS22918 | `3V3_RF868` |

R140 and R141 hold the enables low during MCU reset. FB1 and FB2 feed the respective switch inputs. Each switch has a 1 µF input capacitor, a 1 nF slew-rate capacitor, and quick output discharge connected to the switched rail.

Before disabling a radio, stop its SPI transactions and place its MCU-side SCK, MOSI, MISO, NSS, BUSY, IRQ, RESET, RXEN, and TXEN pins in high-impedance mode with internal pulls disabled. Then drive its enable low. Keep those pins high impedance while that radio is off to prevent back-powering through the signal pins. To enable it, drive its enable high, wait for the rail to settle, then configure its GPIOs and initialize the radio. Leave the other radio's GPIOs and enable state alone.

On a routed prototype, verify each rail and the absence of signal-pin backfeed with both radios off and with either radio on by itself. Repeat during MCU reset and USB suspend. Firmware implementation and mechanical fit require bench validation.
