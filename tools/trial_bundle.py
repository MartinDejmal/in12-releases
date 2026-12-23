"""Offline sestavení a ověření experimentálního obrazu I.2e."""

import hashlib
import struct

SECTOR_SIZE = 0x1000
FALLBACK_START = 0x7c000
BACKUP_START = 0x80000
JOURNAL_START = 0xFA000
BUNDLE_SIZE = JOURNAL_START + SECTOR_SIZE
LEGACY_SIZE = 495920
LEGACY_SHA256 = "0fd3e2eb24ff50f9ab94d9d61802823ef9aff06920af9273992b4db982358415"
TRIAL_MARKER = b"IN12-HV1.0-TRIAL-I2E-4M1M\0"
LAB_MARKER = b"IN12-HV1.0-LOCAL-I1-LAB-4M1M\0"
CRC_SIZE_OFFSET = 0x1010
CRC_VALUE_OFFSET = 0x1014
CRC_END = 0x1018


def _crc_table():
    table = []
    for value in range(256):
        crc = value << 24
        for _ in range(8):
            crc = ((crc << 1) ^ (0x04C11DB7 if crc & 0x80000000 else 0)) & 0xFFFFFFFF
        table.append(crc)
    return table


_CRC_TABLE = _crc_table()


def crc8266(data):
    """CRC jádra ESP8266, MSB první, bez závěrečné inverze."""
    crc = 0xFFFFFFFF
    for byte in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ _CRC_TABLE[(crc >> 24) ^ byte]
    return crc


def _core_crc(image):
    return crc8266(image[:CRC_SIZE_OFFSET] + bytes(8) + image[CRC_END:])


def _segment_region(addr, length, low, high):
    return length > 0 and low <= addr < high and length <= high - addr


def _validate_image(data, start, end, count, modern=False):
    """Ověř hlavičku, všechny segmenty a XOR, vrať konec a marker v datech."""
    is_boot = start == 0
    if end - start < 16 or data[start:start + 4] != bytes((0xE9, count, 2, 0x40)):
        raise ValueError("Neplatná hlavička obrazu ESP8266 (DIO, 4 MiB, 40 MHz).")
    entry, = struct.unpack_from("<I", data, start + 4)
    offset = start + 8
    checksum = 0xEF
    entry_covered = False
    marker_found = False
    lab_marker_found = False
    previous_end = 0
    for index in range(count):
        if offset + 8 > end:
            raise ValueError("Neúplná hlavička segmentu.")
        addr, length = struct.unpack_from("<II", data, offset)
        offset += 8
        if addr % 4 or length == 0 or length > end - offset:
            raise ValueError("Neplatná adresa nebo délka segmentu.")

        executable = False
        if is_boot:
            if index == 0:
                valid = addr == 0x4010F000 and _segment_region(addr, length, 0x4010F000, 0x40110000)
                executable = True
            else:
                valid = _segment_region(addr, length, 0x3FFE8000, 0x40000000)
        elif index == 0:
            valid = addr == 0x40201010 and length >= 8 and _segment_region(addr, length, 0x40201010, 0x40300000)
        elif index == 1 or (modern and index == 2):
            valid = _segment_region(addr, length, 0x40100000, 0x40108000)
            valid &= addr == 0x40100000 if index == 1 else addr >= previous_end
            executable = True
        else:
            valid = _segment_region(addr, length, 0x3FFE8000, 0x40000000)
            valid &= addr == 0x3FFE8000 if index == (3 if modern else 2) else addr >= previous_end
        if not valid:
            raise ValueError("Segment leží mimo očekávanou paměť ESP8266.")
        if executable and addr <= entry < addr + length:
            entry_covered = True
        previous_end = addr + length
        payload = data[offset:offset + length]
        if modern and index == 0:
            payload = bytes(8) + payload[8:]
        if not is_boot:
            marker_found |= TRIAL_MARKER in payload
            lab_marker_found |= LAB_MARKER in payload
        for byte in payload:
            checksum ^= byte
        offset += length
    if entry % 4 or not entry_covered:
        raise ValueError("Vstupní adresa není v proveditelném segmentu.")
    checksum_offset = offset | 15
    if checksum_offset >= end or any(data[offset:checksum_offset]) or data[checksum_offset] != checksum:
        raise ValueError("Chybná výplň nebo XOR kontrolní součet obrazu ESP8266.")
    return checksum_offset + 1, marker_found, lab_marker_found


def _validate_boot(boot, count, padding):
    if len(boot) != SECTOR_SIZE:
        raise ValueError("Boot sektor musí mít přesně 4096 bajtů.")
    end, _, _ = _validate_image(boot, 0, SECTOR_SIZE, count)
    if end >= SECTOR_SIZE or boot[end:] != bytes((padding,)) * (SECTOR_SIZE - end):
        raise ValueError("Chybná výplň boot sektoru.")


def _validate_app(app):
    if not CRC_END < len(app) <= FALLBACK_START or len(app) % 16 or len(app) == LEGACY_SIZE:
        raise ValueError("Aplikace in12-trial zasahuje do vyhrazeného prostoru nebo má neplatnou délku.")
    _validate_boot(app[:SECTOR_SIZE], 2, 0xAA)
    end, trial, lab = _validate_image(app, SECTOR_SIZE, len(app), 5, modern=True)
    if end != len(app) or not trial or lab:
        raise ValueError("Neplatný profil aplikace in12-trial.")
    declared_size, declared_crc = struct.unpack_from("<II", app, CRC_SIZE_OFFSET)
    if declared_size != len(app) or declared_crc != _core_crc(app):
        raise ValueError("Vstupní aplikace má nesprávnou délku nebo CRC jádra.")


def _validate_legacy(legacy):
    if len(legacy) != LEGACY_SIZE or hashlib.sha256(legacy).hexdigest() != LEGACY_SHA256:
        raise ValueError("Záloha SV1.2 musí odpovídat doloženému originálu SHA-256.")
    if BACKUP_START + len(legacy) > JOURNAL_START:
        raise ValueError("Záloha SV1.2 zasahuje do žurnálu.")
    _validate_boot(legacy[:SECTOR_SIZE], 1, 0xAA)
    end, _, _ = _validate_image(legacy, SECTOR_SIZE, len(legacy), 4)
    if end != len(legacy):
        raise ValueError("Neplatný konec obrazu SV1.2.")


def build(app: bytes, legacy: bytes, boot: bytes) -> bytes:
    """Sestaví soukromý experimentální obraz pro flash od adresy 0."""
    _validate_app(app)
    _validate_legacy(legacy)
    _validate_boot(boot, 1, 0xFF)

    active = bytearray(boot + app[SECTOR_SIZE:])
    # CRC jádra pokrývá nový boot sektor i aplikaci; XOR aplikace oba údaje ignoruje.
    struct.pack_into("<I", active, CRC_VALUE_OFFSET, _core_crc(active))
    bundle = bytearray(b"\xff" * BUNDLE_SIZE)
    bundle[:len(active)] = active
    bundle[BACKUP_START:BACKUP_START + len(legacy)] = legacy
    return bytes(bundle)


def verify(bundle: bytes, app: bytes, legacy: bytes, boot: bytes) -> None:
    """Ověří celý obraz proti originálním vstupům, při neshodě vyvolá ValueError."""
    if bundle != build(app, legacy, boot):
        raise ValueError("Experimentální obraz I.2e neodpovídá ověřeným vstupům.")
