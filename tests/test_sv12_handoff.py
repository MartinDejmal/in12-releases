"""Offline regression tests for the original SV1.2 OTA handoff."""

import hashlib
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import sv12_handoff as handoff
import trial_bundle as trial
from test_trial_bundle import boot_sector, esp_image, flipped, make_legacy


def make_bundle(legacy):
    image = bytearray(boot_sector(custom=True) + esp_image([
        (0x40201010, bytes(8) + handoff.TRIAL_MARKER),
        (0x40100000, bytes(8)),
        (0x40100008, bytes(4)),
        (0x3FFE8000, bytes(4)),
        (0x3FFE8004, bytes(4)),
    ], 0x40100000))
    crc = trial.crc8266(image)
    struct.pack_into("<II", image, 0x1010, len(image), crc)
    bundle = bytearray(b"\xff" * handoff.BUNDLE_SIZE)
    bundle[:len(image)] = image
    bundle[handoff.BACKUP_START:handoff.BACKUP_START + len(legacy)] = legacy
    return bytes(bundle)


class HandoffTest(unittest.TestCase):
    def setUp(self):
        self.legacy = make_legacy()
        self.bundle = make_bundle(self.legacy)

    def verify(self, bundle):
        with patch.object(handoff, "LEGACY_SHA256", hashlib.sha256(self.legacy).hexdigest()):
            handoff.verify_transition(bundle, self.legacy)

    def test_exact_staging_and_limit(self):
        self.assertEqual(handoff.stage_start(495920, 0xFB000), 0x205000)
        self.assertEqual(handoff.stage_start(495920, 0x286000), 0x7A000)
        with self.assertRaises(ValueError):
            handoff.stage_start(495920, 0x286001)

    def test_full_transition_and_repeat(self):
        self.verify(self.bundle)

    def test_wrong_header_crc_backup_or_padding(self):
        for offset in (0, 1, 2, 3, 0x1000, 0x1001, 0x1010, 0x1014,
                       0x70000, 0x80000, 0x81000, 0xF9FFF, 0xFA000):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                self.verify(flipped(self.bundle, offset))

    def test_header_mode_rewrite(self):
        staged = handoff.stage_image(self.bundle, flash_mode=3)
        self.assertNotEqual(staged, self.bundle)
        self.assertEqual(staged[2], 3)
        self.assertEqual(staged[:2] + staged[3:], self.bundle[:2] + self.bundle[3:])

    def test_copy_includes_final_journal_and_preserves_settings(self):
        staging = handoff.stage_start(len(self.legacy), len(self.bundle))
        flash = bytearray(b"\x55" * handoff.FS_START)
        flash[staging:staging + len(self.bundle)] = self.bundle
        handoff.copy_raw(flash, staging, 0, len(self.bundle))
        self.assertEqual(flash[handoff.JOURNAL_START:handoff.BUNDLE_SIZE], b"\xff"*4096)
        self.assertEqual(flash[0x100000:0x200000], b"\x55"*0x100000)
        self.assertEqual(flash[staging:staging + len(self.bundle)], self.bundle)


if __name__ == "__main__":
    unittest.main()
