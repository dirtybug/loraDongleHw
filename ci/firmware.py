#!/usr/bin/env python3
"""Build and MISRA-check the sources selected by the Keil project."""

from __future__ import annotations

import os
import re
import shlex
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SW = ROOT / "sw"
PROJECT = SW / "MDK-ARM" / "LoRa_DualBand.uvprojx"
OUTPUT = ROOT / "output" / "firmware-ci"
CMSIS_REF_PATH = re.compile(
    r"^(?:\.\./)+AppData/Local/Arm/Packs/ARM/CMSIS/6\.4\.0/(.*)$"
)
RTX_REF_PATH = re.compile(
    r"^(?:\.\./)+AppData/Local/Arm/Packs/ARM/CMSIS-RTX/5\.9\.0/(.*)$"
)


def project_data():
    tree = ET.parse(PROJECT)
    target = tree.find("./Targets/Target")
    if target is None:
        raise RuntimeError(f"No Target found in {PROJECT}")
    settings = target.find("./TargetOption/TargetArmAds/Cads/VariousControls")
    if settings is None:
        raise RuntimeError("Keil C compiler settings were not found")
    return target, settings


def resolve_keil_path(value: str, base: Path) -> Path:
    value = value.replace("\\", "/").strip()
    cmsis_match = CMSIS_REF_PATH.match(value)
    if cmsis_match:
        return Path(os.environ.get("CMSIS_6_ROOT", "/opt/CMSIS_6")) / cmsis_match.group(1)
    rtx_match = RTX_REF_PATH.match(value)
    if rtx_match:
        return Path(os.environ.get("CMSIS_RTX_ROOT", "/opt/CMSIS-RTX")) / rtx_match.group(1)
    return (base / value).resolve()


def compile_settings(settings):
    project_dir = PROJECT.parent
    include_text = settings.findtext("IncludePath", "")
    include_dirs = [
        resolve_keil_path(entry, project_dir)
        for entry in include_text.split(";")
        if entry.strip()
    ]
    source_root = SW / "App"
    include_dirs.extend(path for path in (source_root,) if path.exists())
    include_dirs.extend(path for path in source_root.rglob("*") if path.is_dir())

    define_text = settings.findtext("Define", "")
    defines = []
    for entry in define_text.split(","):
        entry = entry.strip().replace('\\"', '"')
        if entry:
            defines.append("-D" + entry)
    return list(dict.fromkeys(include_dirs)), defines


def project_sources(target):
    project_dir = PROJECT.parent
    sources = []
    for file_node in target.findall("./Groups/Group/Files/File"):
        if file_node.findtext("FileOption/CommonProperty/IncludeInBuild") == "0":
            continue
        path_text = file_node.findtext("FilePath", "")
        if Path(path_text).suffix.lower() not in {".c", ".s"}:
            continue
        source = resolve_keil_path(path_text, project_dir)
        if source.name.lower() == "startup_stm32g0b1xx.s":
            source = SW / "MDK-ARM" / "startup_stm32g0b1xx_gcc.S"
        if not source.is_file():
            raise FileNotFoundError(f"Keil project source does not exist: {source}")
        sources.append(source)
    if not sources:
        raise RuntimeError("No C/assembly source files were found in the Keil project")
    return sources


def compiler_flags(include_dirs, defines):
    flags = [
        "-mcpu=cortex-m0plus", "-mthumb", "-std=gnu11", "-O2", "-g",
        "-ffunction-sections", "-fdata-sections", "-fno-common",
        "-Wall", "-Wextra",
    ]
    flags.extend(defines)
    flags.extend("-I" + str(path) for path in include_dirs)
    return flags


def build():
    target, settings = project_data()
    include_dirs, defines = compile_settings(settings)
    sources = project_sources(target)
    output_dir = OUTPUT / "obj"
    output_dir.mkdir(parents=True, exist_ok=True)
    common = compiler_flags(include_dirs, defines)
    objects = []

    for index, source in enumerate(sources):
        obj = output_dir / f"{index:02d}_{source.stem}.o"
        command = ["arm-none-eabi-gcc", *common]
        if source.suffix.lower() == ".s" or source.suffix == ".S":
            command.extend(["-x", "assembler-with-cpp"])
        command.extend(["-c", str(source), "-o", str(obj)])
        print("+", shlex.join(command), flush=True)
        subprocess.run(command, cwd=ROOT, check=True)
        objects.append(obj)

    elf = OUTPUT / "LoRa_DualBand.elf"
    map_file = OUTPUT / "LoRa_DualBand.map"
    linker_script = SW / "MDK-ARM" / "STM32G0B1RETx_FLASH.ld"
    link_command = [
        "arm-none-eabi-gcc", "-mcpu=cortex-m0plus", "-mthumb",
        "-nostartfiles", "--specs=nosys.specs",
        *[str(obj) for obj in objects],
        "-T" + str(linker_script),
        "-Wl,--gc-sections", "-Wl,--print-memory-usage",
        "-Wl,-Map=" + str(map_file), "-Wl,--cref",
        "-lc", "-lm", "-lnosys", "-lgcc", "-o", str(elf),
    ]
    print("+", shlex.join(link_command), flush=True)
    subprocess.run(link_command, cwd=ROOT, check=True)
    subprocess.run(
        ["arm-none-eabi-objcopy", "-O", "ihex", str(elf), str(OUTPUT / "LoRa_DualBand.hex")],
        cwd=ROOT, check=True,
    )
    subprocess.run(["arm-none-eabi-size", str(elf)], cwd=ROOT, check=True)
    print(f"Firmware outputs: {OUTPUT}")


def misra():
    target, settings = project_data()
    include_dirs, defines = compile_settings(settings)
    app_root = (SW / "App").resolve()
    sources = [
        source for source in project_sources(target)
        if source.suffix.lower() == ".c" and source.resolve().is_relative_to(app_root)
    ]
    if not sources:
        raise RuntimeError("No application C sources found for MISRA analysis")

    OUTPUT.mkdir(parents=True, exist_ok=True)
    report = OUTPUT / "misra-cppcheck.txt"
    command = [
        "cppcheck", "--enable=warning,style,performance,portability",
        "--std=c11", "--platform=" + str(ROOT / "ci" / "cppcheck-platform.xml"),
        "--addon=misra", "--inline-suppr",
        "--suppressions-list=" + str(ROOT / "ci" / "misra.suppress"),
        "--error-exitcode=1", "--template=gcc",
        *defines, *["-I" + str(path) for path in include_dirs],
        *[str(path) for path in sources],
    ]
    print("+", shlex.join(command), flush=True)
    result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True)
    full_output = result.stdout + result.stderr
    report.write_text(full_output, encoding="utf-8")
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    findings = re.findall(r"\[misra-c2012-[^\]]+\]", full_output)
    print(f"MISRA report: {report}")
    if result.returncode != 0 or findings:
        print(f"Cppcheck returned {result.returncode}; MISRA findings: {len(findings)}")
        return 1
    print("No Cppcheck MISRA C:2012 findings in application sources.")
    return 0


def emulate():
    elf = OUTPUT / "LoRa_DualBand.elf"
    if not elf.is_file():
        build()
    platform_file = Path(os.environ.get(
        "RENODE_PLATFORM_FILE",
        "/opt/renode_1.17.1--dotnet/platforms/cpus/stm32g0.repl",
    ))
    if not platform_file.is_file():
        raise FileNotFoundError(f"Renode STM32G0 platform not found: {platform_file}")

    platform_text = platform_file.read_text(encoding="utf-8")
    platform_text, flash_count = re.subn(
        r"(flash:\s*Memory\.MappedMemory\s+@\s+sysbus\s+0x08000000\s*\n\s*size:\s*)0x20000",
        r"\g<1>0x80000",
        platform_text,
        count=1,
    )
    platform_text, ram_count = re.subn(
        r"(ram:\s*Memory\.MappedMemory\s+@\s+sysbus\s+0x20000000\s*\n\s*size:\s*)0xC000",
        r"\g<1>0x24000",
        platform_text,
        count=1,
    )
    rcc_replacements = [
        ("data = {'hsion': 1, 'pllon': 0, 'sw': 0, 'lsion': 0}", "data = {'hsion': 1, 'hseon': 0, 'pllon': 0, 'sw': 0, 'lsion': 0}"),
        ("data['pllon'] = (request.Value >> 24) & 0x1", "data['hseon'] = (request.Value >> 16) & 0x1" + chr(10) + "data['pllon'] = (request.Value >> 24) & 0x1"),
        ("request.Value = (data['hsion'] << 8) | (data['hsion'] << 10) | (data['pllon'] << 25)", "request.Value = (data['hsion'] << 8) | (data['hsion'] << 10) | (data['hseon'] << 16) | (data['hseon'] << 17) | (data['pllon'] << 25)"),
    ]
    for old, new in rcc_replacements:
        if old not in platform_text:
            raise RuntimeError("Renode STM32G0 RCC model did not match the expected HSE/PLL registers")
        platform_text = platform_text.replace(old, new, 1)
    if flash_count != 1 or ram_count != 1:
        raise RuntimeError("Could not adapt Renode memory sizes for STM32G0B1RE")

    OUTPUT.mkdir(parents=True, exist_ok=True)
    repl = OUTPUT / "stm32g0b1re.repl"
    repl.write_text(platform_text, encoding="utf-8")

    symbols = subprocess.run(
        ["arm-none-eabi-nm", "-n", str(elf)],
        cwd=ROOT, check=True, text=True, capture_output=True,
    ).stdout
    addresses = {}
    for line in symbols.splitlines():
        match = re.match(r"^([0-9a-fA-F]+)\s+\w\s+(Reset_Handler|_estack)$", line)
        if match:
            addresses[match.group(2)] = int(match.group(1), 16)
    if "Reset_Handler" not in addresses or "_estack" not in addresses:
        raise RuntimeError("Could not find Reset_Handler and _estack in the firmware ELF")

    resc = OUTPUT / "run-firmware.resc"
    commands = [
        'mach create "STM32G0B1RE"',
        f"machine LoadPlatformDescription @{repl}",
        f"sysbus LoadELF @{elf}",
        f"sysbus.cpu SP 0x{addresses['_estack']:08X}",
        f"sysbus.cpu PC 0x{addresses['Reset_Handler']:08X}",
        "start",
        'emulation RunFor "0.05"',
        "pause",
        "sysbus.cpu PC",
        'log "RENODE_SMOKE_OK"',
        "quit",
    ]
    resc.write_text("\n".join(commands) + "\n", encoding="utf-8")
    result = subprocess.run(
        ["renode", "--console", "--disable-gui", str(resc)],
        cwd=ROOT, text=True, capture_output=True,
    )
    log = result.stdout + result.stderr
    (OUTPUT / "renode.log").write_text(log, encoding="utf-8")
    sys.stdout.write(log)
    if result.returncode != 0 or "RENODE_SMOKE_OK" not in log:
        print(f"Renode failed with exit code {result.returncode}", file=sys.stderr)
        return 1
    print(f"Renode smoke run completed: {OUTPUT / 'renode.log'}")
    return 0

def main():
    if len(sys.argv) != 2 or sys.argv[1] not in {"build", "misra", "emulate"}:
        print("Usage: python3 ci/firmware.py {build|misra|emulate}", file=sys.stderr)
        return 2
    OUTPUT.mkdir(parents=True, exist_ok=True)
    if sys.argv[1] == "build":
        build()
        return 0
    if sys.argv[1] == "misra":
        return misra()
    return emulate()


if __name__ == "__main__":
    raise SystemExit(main())