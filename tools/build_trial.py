"""Offline I.2e. Link a private ROM stage for this one specific trial."""
import hashlib
import operator
import os
import struct
import subprocess
import sys
import zlib
from functools import reduce
from pathlib import Path

import trial_bundle as tb

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/I2e"
PKGS = Path(os.environ.get("PLATFORMIO_CORE_DIR") or Path.home()/".platformio") / "packages"
ROM = PKGS / "framework-arduinoespressif8266/bootloaders/eboot"


def xtensa(tool, *args):
    exe = PKGS / "toolchain-xtensa/bin" / ("xtensa-lx106-elf-" + tool + (".exe" if os.name == "nt" else ""))
    return subprocess.check_output([exe, *args], cwd=OUT)


def loader(app, legacy):
    if len(app) == len(legacy):
        raise ValueError("Ambiguous trial extent")
    normalized = app[4096:4112] + bytes(8) + app[4120:]
    config = (f"#define APP_SIZE {len(app)}u\n"
              f"#define APP_CRC 0x{zlib.crc32(normalized):08x}u\n"
              f"#define LEGACY_FULL_CRC 0x{zlib.crc32(legacy):08x}u\n"
              f"#define LEGACY_CRC 0x{zlib.crc32(legacy[4096:]):08x}u\n")
    (OUT / "trial_config.h").write_text(config, encoding="ascii")
    xtensa("gcc", "-std=gnu99", "-Os", "-Wall", "-Wextra", "-Werror", "-fno-builtin",
           "-ffunction-sections", "-fdata-sections", "-mlongcalls", "-mno-text-section-literals",
           "-nostdlib", "-I.", "-L", ROM, "-T", ROM / "eboot.ld", "-Wl,--gc-sections",
           "-Wl,-Map,loader.map", "-umain", ROOT / "boot/loader.c", "-o", "loader.elf")
    elf = (OUT / "loader.elf").read_bytes()
    entry, = struct.unpack_from("<I", elf, 24)
    if xtensa("nm", "-u", "loader.elf").strip():
        raise ValueError("Unresolved ROM dependencies")
    for line in xtensa("objdump", "-h", "loader.elf").decode().splitlines():
        fields = line.split()
        if len(fields) >= 5 and fields[0].isdigit() and int(fields[2], 16):
            name, address = fields[1], int(fields[3], 16)
            if name == ".text" and address == 0x4010f000:
                continue
            if name == ".bss" and address == 0x3ffe8000 and int(fields[2],16) <= 4096:
                continue
            if address:
                raise ValueError(f"Unexpected loader section {line}")
    xtensa("objcopy", "-O", "binary", "-j", ".text", "loader.elf", "loader.text")
    code = (OUT / "loader.text").read_bytes()
    data = struct.pack("<4BIII", 0xe9, 1, 2, 0x40, entry, 0x4010f000, len(code)) + code
    data += bytes(15 - len(data) % 16) + bytes([reduce(operator.xor, code, 0xef)])
    print(f"ROM stage {len(data)} B, entry {entry:#x}")
    return data.ljust(4096, b"\xff")


def inputs():
    from sv12_handoff import verify_transition
    OUT.mkdir(parents=True, exist_ok=True)
    subprocess.run([sys.executable, "-B", "tools/check_build.py", "in12-trial"], cwd=ROOT, check=True)
    app = (ROOT / ".pio/build/in12-trial/firmware.bin").read_bytes()
    legacy = (ROOT / "build/I2c/IN12-SV1.2.bin").read_bytes()
    boot = loader(app, legacy)
    bundle = tb.build(app, legacy, boot)
    verify_transition(bundle, legacy)
    return app, legacy, boot, bundle


def verified_transition() -> bytes:
    """Return only the exact, previously simulated build, never a generic BIN."""
    candidate = (OUT / "IN12-I2e.trial").read_bytes()
    receipt = (OUT / "simulation.sha256").read_text(encoding="ascii").strip()
    if hashlib.sha256(candidate).hexdigest() != receipt:
        raise ValueError("Chybí úspěšná simulace tohoto obrazu I.2e.")
    _, _, _, expected = inputs()
    if candidate != expected:
        raise ValueError("Obraz neodpovídá aktuálnímu sestavení a původní SV1.2.")
    return candidate


def main():
    (OUT / "simulation.sha256").unlink(missing_ok=True)
    app, legacy, boot, bundle = inputs()
    tmp = OUT / "candidate.tmp"
    tmp.write_bytes(bundle)
    tb.verify(tmp.read_bytes(), app, legacy, boot)
    path = OUT / "IN12-I2e.trial"
    tmp.replace(path)
    print(path.name, len(bundle), hashlib.sha256(bundle).hexdigest())


if __name__ == "__main__":
    main()
