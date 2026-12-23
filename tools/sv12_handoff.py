"""Offline model of the SV1.2 ArduinoOTA updater and its original eboot."""

import argparse
import hashlib
from pathlib import Path
import struct

from trial_bundle import (
    BACKUP_START, BUNDLE_SIZE, JOURNAL_START, LEGACY_SHA256, LEGACY_SIZE,
    SECTOR_SIZE, crc8266,
)

FS_START = 0x300000
TRIAL_MARKER = b"IN12-HV1.0-TRIAL-I2E-4M1M\0"
ERASED = b"\xff"


def round_sector(size):
    return (size + SECTOR_SIZE - 1) & ~(SECTOR_SIZE - 1)


def stage_start(sketch_size, update_size):
    """SV1.2 Updater.begin(U_FLASH), 0x4021e626–0x4021e66e."""
    if sketch_size <= 0 or update_size <= 0:
        raise ValueError("Prázdný obraz pro ArduinoOTA.")
    start = FS_START - round_sector(update_size)
    if start < round_sector(sketch_size):
        raise ValueError("Nedostatek místa pro staging ArduinoOTA SV1.2.")
    return start


def parse_image(data, start, limit, count, modern=False):
    """Check both headers, segment bounds, entry and ESP8266 XOR."""
    if limit > len(data) or limit - start < 16:
        raise ValueError("Neúplný obraz ESP8266.")
    expected = bytes((0xE9, count, 2, 0x40))
    if data[start:start + 4] != expected:
        raise ValueError("Neočekávaná hlavička E9, segmenty nebo DIO/4 MiB.")
    entry, = struct.unpack_from("<I", data, start + 4)
    offset = start + 8
    checksum = 0xEF
    entry_covered = False
    for index in range(count):
        if offset + 8 > limit:
            raise ValueError("Neúplná hlavička segmentu.")
        address, size = struct.unpack_from("<II", data, offset)
        offset += 8
        end = address + size
        if not size or size > limit - offset:
            raise ValueError("Neplatná délka segmentu.")
        if start == 0:
            executable = address == 0x4010F000 and end <= 0x40110000
            valid = executable
        elif index == 0:
            executable = False
            valid = address == 0x40200000 + offset and end <= 0x40300000
        else:
            # Original eboot implements <= 0x3fffffff, 0x40100000..0x40107fff.
            # Restrict full ranges to application RAM, not merely first address.
            executable = 0x40100000 <= address and end <= 0x40108000
            valid = executable or (0x3FFE8000 <= address and end <= 0x40000000)
        if not valid:
            raise ValueError("Segment nelze zavést archivním ebootem.")
        entry_covered |= executable and address <= entry < end
        payload = data[offset:offset + size]
        if modern and index == 0:
            if size < 8:
                raise ValueError("Chybí kontrolní slova Arduino.")
            payload = bytes(8) + payload[8:]
        for byte in payload:
            checksum ^= byte
        offset += size
    checksum_offset = offset | 15
    if not entry_covered or checksum_offset >= limit:
        raise ValueError("Neplatný vstup nebo konec obrazu.")
    if any(data[offset:checksum_offset]) or data[checksum_offset] != checksum:
        raise ValueError("Neplatný XOR nebo výplň ESP8266.")
    return checksum_offset + 1


def stage_image(bundle, flash_mode=2):
    """Original Updater changes only mode byte [2] before write."""
    if len(bundle) < 4 or bundle[0] != 0xE9 or bundle[3] >> 4 != 4:
        raise ValueError("SV1.2 vyžaduje E9 a tento model předpokládá 4 MiB flash.")
    staged = bytearray(bundle)
    staged[2] = flash_mode
    return bytes(staged)


def copy_raw(flash, source, destination, length):
    """Model the original eboot forward copy in whole sectors."""
    for index in range(round_sector(length) // SECTOR_SIZE):
        offset = index * SECTOR_SIZE
        position = destination + offset
        flash[position:position + SECTOR_SIZE] = ERASED * SECTOR_SIZE
        flash[position:position + SECTOR_SIZE] = flash[
            source + offset:source + offset + SECTOR_SIZE
        ]


def check_erased(data, start, end):
    if data[start:end] != ERASED * (end - start):
        raise ValueError("Mezera nebo žurnál není vyplněn FF.")


def verify_transition(bundle: bytes, legacy: bytes) -> None:
    """Verify the private I.2e image and model two transfers via old eboot."""
    if len(bundle) != BUNDLE_SIZE or len(legacy) != LEGACY_SIZE:
        raise ValueError("Neočekávaná délka balíčku I.2e nebo SV1.2.")
    if hashlib.sha256(legacy).hexdigest() != LEGACY_SHA256:
        raise ValueError("Archiv SV1.2 neodpovídá doloženému originálu.")
    legacy_boot_end = parse_image(legacy, 0, SECTOR_SIZE, 1)
    if legacy[legacy_boot_end:SECTOR_SIZE] != b"\xaa" * (SECTOR_SIZE - legacy_boot_end):
        raise ValueError("Neplatná výplň archivního ebootu.")
    if parse_image(legacy, SECTOR_SIZE, len(legacy), 4) != len(legacy):
        raise ValueError("Neplatná délka aplikace SV1.2.")

    boot_end = parse_image(bundle, 0, SECTOR_SIZE, 1)
    check_erased(bundle, boot_end, SECTOR_SIZE)
    app_size, expected_crc = struct.unpack_from("<II", bundle, 0x1010)
    if not SECTOR_SIZE < app_size <= BACKUP_START:
        raise ValueError("Neplatná délka aplikace I.2e.")
    if parse_image(bundle, SECTOR_SIZE, app_size, 5, modern=True) != app_size:
        raise ValueError("Délka aplikace nesouhlasí s přímým startem archivního ebootu.")
    if TRIAL_MARKER not in bundle[SECTOR_SIZE:app_size]:
        raise ValueError("Chybí marker I.2e.")
    if crc8266(bundle[:0x1010] + bytes(8) + bundle[0x1018:app_size]) != expected_crc:
        raise ValueError("CRC jádra neodpovídá vlastnímu zavaděči.")
    check_erased(bundle, app_size, BACKUP_START)
    if bundle[BACKUP_START:BACKUP_START + len(legacy)] != legacy:
        raise ValueError("Balíček neobsahuje úplnou zálohu SV1.2 včetně ebootu.")
    check_erased(bundle, BACKUP_START + len(legacy), JOURNAL_START)
    check_erased(bundle, JOURNAL_START, BUNDLE_SIZE)

    # Old updater stores data immediately below its SPIFFS boundary.
    staging = stage_start(len(legacy), len(bundle))
    if staging < BUNDLE_SIZE:
        raise ValueError("Zdroj a cíl se při prvním kopírování překrývají.")
    staged = stage_image(bundle)
    if staged != bundle:
        raise ValueError("Updater mění obraz, CRC I.2e by nesouhlasilo.")
    flash = bytearray(ERASED * FS_START)
    flash[:len(legacy)] = legacy
    flash[staging:staging + len(staged)] = staged
    copy_raw(flash, staging, 0, len(staged))
    if flash[:len(bundle)] != bundle:
        raise ValueError("První kopírování archivním ebootem změnilo balíček.")
    # eboot loads the application at 0x1000 directly; I.2e must request a reboot.
    parse_image(flash, SECTOR_SIZE, app_size, 5, modern=True)

    # Model successful rollback, including replacement of original sector zero.
    # This is the intended state after rollback, not a model of loader C code.
    flash[:round_sector(len(legacy))] = flash[
        BACKUP_START:BACKUP_START + round_sector(len(legacy))
    ]
    if flash[:len(legacy)] != legacy:
        raise ValueError("Po návratu chybí přesný původní boot nebo aplikace.")
    check_erased(flash, len(legacy), round_sector(len(legacy)))
    # Restored sketch-size scan ignores the backup, so the same staging is used.
    restored_size = parse_image(flash, SECTOR_SIZE, len(legacy), 4)
    if stage_start(restored_size, len(bundle)) != staging:
        raise ValueError("Po návratu se změnilo rozložení stagingu.")
    flash[staging:staging + len(staged)] = staged
    copy_raw(flash, staging, 0, len(staged))
    if flash[:len(bundle)] != bundle:
        raise ValueError("Opakovaný přechod po návratu nedává původní balíček.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("legacy", type=Path)
    args = parser.parse_args()
    verify_transition(args.bundle.read_bytes(), args.legacy.read_bytes())
    print("SV1.2 → I.2e → SV1.2 → I.2e: offline kontrola prošla.")


if __name__ == "__main__":
    main()
