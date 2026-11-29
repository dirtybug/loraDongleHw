# Firmware emulator

The GitHub Actions workflow builds `LoRa_DualBand.elf`, runs it on Renode's STM32G0 model, and uploads the emulator log. The `emulate` command can also be run inside the `lora-firmware-ci` container:

```sh
python3 ci/firmware.py emulate
```

The launcher expands the model memory map to the STM32G0B1RE size and supplies HSE/PLL-ready status so the firmware can pass its clock setup. Renode models the CPU and selected peripherals; it does not model the attached LoRa transceivers or reproduce board electrical behavior. Treat this as a startup/firmware execution smoke test, not a hardware-equivalence test.