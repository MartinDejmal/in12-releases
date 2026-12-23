"""Offline verification of an already-built in12-lab firmware image."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import json
import zlib

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / ".pio" / "build" / "in12-lab"
IRAM_START = 0x40100000
IRAM_END = 0x40108000  # 32 KiB IRAM in the in12-lab configuration.
REFRESH_NAME = "in12::(anonymous namespace)::refresh()"


def objdump_path():
    core_dir = Path(os.environ.get("PLATFORMIO_CORE_DIR") or Path.home() / ".platformio")
    base = core_dir / "packages" / "toolchain-xtensa" / "bin" / "xtensa-lx106-elf-objdump"
    for candidate in (base, base.with_suffix(".exe")):
        if candidate.is_file():
            return candidate
    raise RuntimeError(f"Xtensa objdump unavailable at {base}")


def objdump(tool, elf, *options):
    return subprocess.check_output(
        [str(tool), *options, str(elf)], text=True, encoding="utf-8", errors="replace"
    )


def verify_iram(tool, elf, name=REFRESH_NAME):
    symbols = objdump(tool, elf, "-t", "-C")
    pattern = re.compile(
        r"^([0-9a-fA-F]+)\s+\S+\s+F\s+(\S+)\s+([0-9a-fA-F]+)\s+"
        + re.escape(name) + r"\s*$", re.MULTILINE
    )
    matches = pattern.findall(symbols)
    if len(matches) != 1:
        raise RuntimeError(f"Expected one {name} symbol, found {len(matches)}")
    address_hex, section, size_hex = matches[0]
    address, size = int(address_hex, 16), int(size_hex, 16)
    if size == 0 or address < IRAM_START or address + size > IRAM_END:
        raise RuntimeError(f"{name} code outside IRAM: {address:#x}, {size} bytes")
    # Xtensa mixes 16- and 24-bit instructions. Linear disassembly across
    # jump padding can lose instruction alignment and produce spurious calls.
    # Decode each reachable basic block afresh from its actual entry address.
    pattern = re.compile(
        r"^\s*([0-9a-fA-F]+):\s+([0-9a-fA-F]+)\s+([a-z0-9.]+)\s*(.*)$"
    )
    end = address + size
    pending = [address]
    visited = set()

    def queue(target):
        if not address <= target < end:
            raise RuntimeError(f"Control flow exits {name}: {target:#x}")
        if target not in visited:
            pending.append(target)

    while pending:
        cursor = pending.pop()
        if cursor in visited:
            continue
        instructions = objdump(
            tool, elf, "-d", "-C", f"--start-address={cursor:#x}", f"--stop-address={end:#x}"
        )
        for line in instructions.splitlines():
            match = pattern.match(line)
            if not match:
                continue
            pc_hex, encoding, mnemonic, operands = match.groups()
            pc = int(pc_hex, 16)
            if pc != cursor:
                raise RuntimeError(f"Missing instruction at {cursor:#x}")
            if pc in visited:
                break
            visited.add(pc)
            cursor = pc + len(encoding) // 2

            if mnemonic.startswith("call") or mnemonic == "jx":
                raise RuntimeError(f"Unexpected call or indirect jump in {name}: {line.strip()}")
            if mnemonic.startswith("ret"):
                break
            if mnemonic in ("ill", "ill.n", "break", "break.n") or mnemonic.startswith("."):
                raise RuntimeError(f"Unexpected instruction in {name}: {line.strip()}")
            if mnemonic == "j" or mnemonic.startswith(("b", "loop")):
                # The destination of these direct branches is the last
                # operand, followed by its optional symbolic annotation.
                target = re.match(r"([0-9a-fA-F]+)(?:\s|$)", operands.partition("<")[0].rsplit(",", 1)[-1].strip())
                if not target:
                    raise RuntimeError(f"Cannot decode branch destination: {line.strip()}")
                queue(int(target.group(1), 16))
                if mnemonic != "j":
                    queue(cursor)
                break
        else:
            raise RuntimeError(f"Control flow falls through undecoded bytes at {cursor:#x}")
    if not visited:
        raise RuntimeError(f"{name} contains no reachable instructions")
    print(f"{name}: {address:#010x}, {size} bytes, {section}, {len(visited)} reachable instructions, no calls")


def verify_web(image, html):
    offset = 0
    count = 0
    while True:
        offset = image.find(b"\x1f\x8b\x08", offset)
        if offset < 0:
            break
        try:
            decoder = zlib.decompressobj(16 + zlib.MAX_WBITS)
            decoded = decoder.decompress(image[offset:], len(html) + 1)
            if decoder.eof and decoded == html:
                compressed_size = len(image) - offset - len(decoder.unused_data)
                print(f"Web gzip: offset {offset:#x}, {compressed_size} bytes, matches {len(html)} bytes of HTML")
                count += 1
        except zlib.error:
            # Other byte sequences may look like a gzip member header.
            pass
        offset += 3
    if not count:
        raise RuntimeError("No gzip member matches the indicated page exactly")


def describe(path, data):
    print(f"{path.name}: {len(data)} bytes, SHA-256 {hashlib.sha256(data).hexdigest()}")


def main():
    profile = sys.argv[1] if len(sys.argv)>1 else "in12-lab"
    if profile not in ("in12-lab","in12-storage-test","in12-peripherals-test","in12-trial"):
        raise RuntimeError("Unexpected build profile")
    elf = BUILD.parent / profile / "firmware.elf"
    binary = BUILD.parent / profile / "firmware.bin"
    html = ROOT / "web" / "index.html"
    elf_bytes, image, html_bytes = (path.read_bytes() for path in (elf, binary, html))
    marker = b"IN12-HV1.0-LOCAL-I1-LAB-4M1M\0"
    if (marker in image) != (profile == "in12-lab"):
        raise RuntimeError("Unexpected IN-12 local image marker")
    trial = profile == "in12-trial"
    if (b"IN12-HV1.0-TRIAL-I2E-4M1M\0" in image) != trial:
        raise RuntimeError("Unexpected trial marker")
    private = ROOT / "local/rescue.json"
    if private.exists():
        keys = json.loads(private.read_text(encoding="utf-8"))
        key = keys["rescueKey"].encode("ascii")
        if any(secret in image for secret in (key, hashlib.sha256(key).hexdigest().encode(),
                                               keys["apPassword"].encode("ascii"))):
            raise RuntimeError("Private rescue credentials in image")
    if b"/api/device-backup" not in image:
        raise RuntimeError("Missing device credential export")
    verify_iram(objdump_path(), elf)
    symbols = objdump(objdump_path(), elf, "-t", "-C")
    if not re.search(r"^40500000\s+.*\s_FS_start$", symbols, re.M):
        raise RuntimeError("Unexpected filesystem boundary")
    if ("in12::SectorStorage::probe()" in symbols) != (trial or profile == "in12-lab"):
        raise RuntimeError("Wrong persistent storage backend")
    if trial and not all(name in symbols for name in ("uploadPart()", "openArduino()", "uploadComplete()")):
        raise RuntimeError("Missing trial upload route")
    limit = 0x7b000
    if len(image)>limit or (0x300000 - ((limit+4095)&~4095)) < 0x200000:
        raise RuntimeError("Firmware or OTA staging overlaps reserved sectors")
    leds = [line.split(maxsplit=5)[-1] for line in symbols.splitlines()
            if "in12::led_esp_detail::sendRaw(" in line]
    full = profile == "in12-peripherals-test"
    if len(leds) != int(full) or ("in12::AudioController::poll(" in symbols) != full:
        raise RuntimeError("Optional outputs do not match the build profile")
    if full:
        verify_iram(objdump_path(), elf, leds[0])
    if b"retromodding" in html_bytes.lower():
        raise RuntimeError("Attribution belongs only on the about page")
    for name in ("index", "settings", "about", "rescue"):
        data = (ROOT / "web" / (name + ".html")).read_bytes()
        if (b"retromodding" in data.lower()) != (name == "about"):
            raise RuntimeError(f"Incorrect attribution on {name}")
        print(name)
        verify_web(image, data)
    for path, data in ((elf, elf_bytes), (binary, image), (html, html_bytes)):
        describe(path, data)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        print(f"Build verification failed: {exc}", file=sys.stderr)
        sys.exit(1)
