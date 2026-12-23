"""Testy balíčku bez soukromých binárních souborů a bez přístupu k zařízení."""

import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import trial_bundle as trial
from local_ota import inspect_image


def esp_image(segments, entry):
    image = bytearray(struct.pack("<BBBBI", 0xE9, len(segments), 2, 0x40, entry))
    checksum = 0xEF
    for addr, payload in segments:
        image.extend(struct.pack("<II", addr, len(payload)))
        image.extend(payload)
        for byte in payload:
            checksum ^= byte
    image.extend(bytes(15 - len(image) % 16))
    image.append(checksum)
    return image


def boot_sector(legacy=False, custom=False):
    segments = [(0x4010F000, b"\x01" * (8 if custom else 12))]
    if not legacy and not custom:
        segments.append((0x3FFF0000, b"\x10" * 4))
    return esp_image(segments, 0x4010F000).ljust(trial.SECTOR_SIZE, b"\xff" if custom else b"\xaa")


def make_app(marker=trial.TRIAL_MARKER):
    segments = [(0x40201010, bytes(8) + marker), (0x40100000, bytes(8)),
                (0x40100008, bytes(4)), (0x3FFE8000, bytes(8)), (0x3FFE8008, bytes(8))]
    image = boot_sector() + esp_image(segments, 0x40100000)
    struct.pack_into("<II", image, trial.CRC_SIZE_OFFSET, len(image), trial.crc8266(image))
    return bytes(image)


def make_legacy():
    # Pevnou délku originálu naplní syntetická data. SHA se v testu nahradí
    # pouze po dobu jednoho volání; produkční konstanta se nemění.
    flash_size = trial.LEGACY_SIZE - trial.SECTOR_SIZE - 65
    segments = [(0x40201010, bytes(flash_size)), (0x40100000, bytes(8)),
                (0x3FFE8000, bytes(4)), (0x3FFE8004, bytes(4))]
    return bytes(boot_sector(legacy=True) + esp_image(segments, 0x40100000))


def flipped(data, offset):
    result = bytearray(data)
    result[offset] ^= 1
    return bytes(result)


class BundleTest(unittest.TestCase):
    def setUp(self):
        self.app = make_app()
        self.legacy = make_legacy()
        self.boot = bytes(boot_sector(custom=True))
        self.assertEqual(len(self.legacy), trial.LEGACY_SIZE)
        self.digest = hashlib.sha256(self.legacy).hexdigest()

    def build(self, app=None, legacy=None, boot=None):
        with patch.object(trial, "LEGACY_SHA256", self.digest):
            return trial.build(self.app if app is None else app,
                               self.legacy if legacy is None else legacy,
                               self.boot if boot is None else boot)

    def test_crc_reference(self):
        self.assertEqual(trial.crc8266(b"123456789"), 0x0376E6E7)

    def test_layout_and_crc(self):
        bundle = self.build()
        self.assertEqual(len(bundle), 0xFB000)
        self.assertEqual(bundle[:0x1000], self.boot)
        self.assertEqual(bundle[0x1000:0x1014], self.app[0x1000:0x1014])
        self.assertEqual(bundle[0x1018:len(self.app)], self.app[0x1018:])
        length, crc = struct.unpack_from("<II", bundle, 0x1010)
        self.assertEqual(length, len(self.app))
        self.assertLessEqual(length, trial.FALLBACK_START)
        self.assertEqual(bundle[trial.FALLBACK_START:trial.BACKUP_START], b"\xff"*16384)
        self.assertEqual(crc, trial.crc8266(bundle[:0x1010] + bytes(8) + bundle[0x1018:length]))
        self.assertNotEqual(crc, struct.unpack_from("<I", self.app, 0x1014)[0])
        self.assertEqual(bundle[length:0x80000], b"\xff" * (0x80000 - length))
        self.assertEqual(bundle[0x80000:0x80000 + len(self.legacy)], self.legacy)
        self.assertEqual(bundle[0x80000 + len(self.legacy):], b"\xff" * (len(bundle) - 0x80000 - len(self.legacy)))
        with patch.object(trial, "LEGACY_SHA256", self.digest):
            trial.verify(bundle, self.app, self.legacy, self.boot)
            for offset in (0x20, 0x1014, 0x1020, 0x7FFFF, 0x80000, 0xF9FFF, 0xFA000, 0xFAFFF):
                with self.subTest(offset=offset), self.assertRaises(ValueError):
                    trial.verify(flipped(bundle, offset), self.app, self.legacy, self.boot)

    def test_damaged_and_wrong_inputs(self):
        for app in (make_app(trial.LAB_MARKER), make_app(trial.TRIAL_MARKER + trial.LAB_MARKER),
                    flipped(self.app, 0x1010), flipped(self.app, 0x1014), flipped(self.app, 0x1020),
                    self.app[:-1], self.app + bytes(0x80000), self.app[:0x1000]):
            with self.subTest(app_size=len(app)), self.assertRaises(ValueError):
                self.build(app=app)
        for boot in (self.boot[:-1], flipped(self.boot, 0), flipped(self.boot, 16),
                     flipped(self.boot, 0xFFF), bytes(boot_sector())):
            with self.subTest(boot_size=len(boot)), self.assertRaises(ValueError):
                self.build(boot=boot)
        with self.assertRaises(ValueError):
            self.build(legacy=flipped(self.legacy, 0x1000))
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            trial.build(self.app, self.legacy, self.boot)

    def test_existing_offline_uploader_rejects_trial_even_if_renamed(self):
        bundle = self.build()
        with tempfile.TemporaryDirectory() as work:
            for name, image in (("trial.bin", bundle), ("trial.trial", bundle), ("app.bin", self.app)):
                path = Path(work) / name
                path.write_bytes(image)
                with self.subTest(name=name), self.assertRaises(ValueError):
                    inspect_image(path)


if __name__ == "__main__":
    unittest.main()
