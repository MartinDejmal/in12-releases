"""Private credential generation tests over a completely temporary repository."""

import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
import rescue_keys

DEMO_KEY = "0123456789abcdef" * 2
DEMO_AP = "abcdef1234567890abcd"
DEMO_FILE = {"rescueKey": DEMO_KEY, "apPassword": DEMO_AP}


class RescueKeysTest(unittest.TestCase):
    def test_create_and_stable(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            with patch.object(rescue_keys.secrets, "token_hex", side_effect=[DEMO_KEY, DEMO_AP]) as rng:
                header = rescue_keys.generate_rescue_keys(root)
                self.assertEqual([call.args for call in rng.call_args_list], [(16,), (10,)])
            self.assertEqual(header, root / ".pio/generated/rescue_keys.h")
            path = root / "local/rescue.json"
            self.assertEqual(json.loads(path.read_text(encoding="utf-8")), DEMO_FILE)
            original = path.read_bytes()
            output = header.read_text(encoding="ascii")
            self.assertNotIn(DEMO_KEY, output)
            self.assertIn(hashlib.sha256(DEMO_KEY.encode("ascii")).hexdigest(), output)
            self.assertIn("rescueKeyHash[] PROGMEM", output)
            self.assertIn("rescueApPassword[] PROGMEM", output)
            self.assertIn(DEMO_AP, output)
            timestamp = header.stat().st_mtime_ns
            with patch.object(rescue_keys.secrets, "token_hex", side_effect=AssertionError("Unexpected secret rotation")):
                self.assertEqual(rescue_keys.generate_rescue_keys(root), header)
                self.assertEqual(path.read_bytes(), original)
                self.assertEqual(header.stat().st_mtime_ns, timestamp)
                header.write_text("// stale generated file", encoding="ascii")
                rescue_keys.generate_rescue_keys(root)
                self.assertEqual(header.read_text(encoding="ascii"), output)

    def test_invalid_is_never_replaced(self):
        invalid = [b"", b"{bogus", b"\xff", b"[]", json.dumps({"rescueKey": DEMO_KEY}).encode(),
                   json.dumps({"rescueKey": DEMO_KEY, "apPassword": "too-short"}).encode(),
                   json.dumps({"rescueKey": DEMO_KEY.upper(), "apPassword": DEMO_AP}).encode(),
                   json.dumps({**DEMO_FILE, "replacement": "private sentinel"}).encode(),
                   ('{"rescueKey":"' + DEMO_KEY + '","rescueKey":"' + DEMO_KEY +
                    '","apPassword":"' + DEMO_AP + '"}').encode(), b"x" * (rescue_keys.MAX_KEY_FILE_BYTES + 1)]
        for original in invalid:
            with tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                local = root / "local"
                local.mkdir()
                path = local / "rescue.json"
                path.write_bytes(original)
                with patch.object(rescue_keys.secrets, "token_hex", side_effect=AssertionError("Unexpected generation")):
                    with self.assertRaises(rescue_keys.RescueKeyError) as error:
                        rescue_keys.generate_rescue_keys(root)
                self.assertEqual(path.read_bytes(), original)
                self.assertNotIn(DEMO_KEY, str(error.exception))
                self.assertNotIn(DEMO_AP, str(error.exception))
                self.assertFalse((root / ".pio/generated/rescue_keys.h").exists())

    def test_random_lengths_in_temporary_repository(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            rescue_keys.generate_rescue_keys(root)
            value = json.loads((root / "local/rescue.json").read_text(encoding="utf-8"))
            self.assertTrue(rescue_keys._valid_keys(value))
            self.assertTrue(len(value["rescueKey"]) == 32 and len(value["apPassword"]) == 20)
            self.assertTrue(value["rescueKey"] != value["apPassword"])


if __name__ == "__main__":
    unittest.main()
