"""Test only invented input and the documented upgrade wizard envelope."""

import copy
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
import import_sv12 as legacy

FIXTURE = ROOT / "tests" / "fixtures" / "legacy_demo.json"


def demo():
    return json.loads(FIXTURE.read_text(encoding="utf-8"))


class ImportTests(unittest.TestCase):
    def test_confirmed_legacy_1_0(self):
        source = demo()
        original = copy.deepcopy(source)
        preview = legacy.convert_backup(source)
        self.assertEqual(preview["format"], legacy.FORMAT)
        self.assertEqual(preview["settings"], {
            "brightness": 5, "autoBrightness": False, "offsetMinutes": 60,
            "ntpEnabled": True, "thresholds": "10,20,60,90,120,160,200,250"})
        self.assertEqual(preview["extras"]["leds"]["7"], [70,71,72])
        self.assertNotIn("alarms", preview["extras"])
        self.assertNotIn("ntpServer", preview["settings"])
        self.assertNotIn("rtcBasis", preview["settings"])
        self.assertNotIn("dst", preview["settings"])
        self.assertEqual(source, original)
        self.assertEqual(legacy.render_preview(preview), legacy.render_preview(legacy.convert_backup(source)))
        # Applying the same field patch is idempotent and preserves missing values.
        target = {"dst": "eu", "hour24": True, "brightness": 2}
        target.update(preview["settings"])
        after_first = target.copy()
        target.update(legacy.convert_backup(source)["settings"])
        self.assertEqual(target, after_first)
        self.assertEqual(target["dst"], "eu")

    def test_brightness(self):
        source = demo()
        s = source["nastaveni"]["s"]
        for choice in "0123456789":
            s["br"] = choice
            self.assertEqual(legacy.convert_backup(source)["settings"]["brightness"], int(choice) or 10)
        s["br"] = "a"
        patch = legacy.convert_backup(source)["settings"]
        self.assertTrue(patch["autoBrightness"])
        self.assertNotIn("brightness", patch)
        for invalid in (None, "10", False, 5, "5 ", "x", ["a"]):
            s["br"] = invalid
            patch = legacy.convert_backup(source)["settings"]
            self.assertNotIn("brightness", patch)
            self.assertNotIn("autoBrightness", patch)

    def test_zone_and_ntp(self):
        source = demo()
        s = source["nastaveni"]["s"]
        for seconds, minutes in (("-19800", -330), ("0", 0), ("50400", 840), ("-50400", -840)):
            s["zo"] = seconds
            self.assertEqual(legacy.convert_backup(source)["settings"]["offsetMinutes"], minutes)
        for invalid in (None, "-50460", "50460", "61", "1.5", " 3600", 3600):
            s["zo"] = invalid
            self.assertNotIn("offsetMinutes", legacy.convert_backup(source)["settings"])
        s["ntp"] = None
        self.assertIs(legacy.convert_backup(source)["settings"]["ntpEnabled"], False)
        del s["ntp"]
        self.assertNotIn("ntpEnabled", legacy.convert_backup(source)["settings"])
        s["ntp"] = "true"
        self.assertNotIn("ntpEnabled", legacy.convert_backup(source)["settings"])

    def test_explicit_1_2_snapshot(self):
        source = demo()
        source["profil"] = "1.2"
        s = source["nastaveni"]["s"]
        del s["dev"]
        s.update({"br": None, "zo": None, "c2": "c2", "dst": "dst", "udst": None, "dct": "30"})
        patch = legacy.convert_backup(source)["settings"]
        self.assertNotIn("brightness", patch)
        self.assertNotIn("offsetMinutes", patch)
        self.assertEqual(patch["hour24"], True)
        self.assertEqual(patch["dst"], "eu")
        self.assertEqual(patch["transition"], 3)
        s.update({"dst": None, "udst": "udst", "c2": None, "dct": "120"})
        patch = legacy.convert_backup(source)["settings"]
        self.assertEqual(patch["hour24"], False)
        self.assertEqual(patch["dst"], "us")
        self.assertEqual(patch["transition"], 12)
        s["udst"] = None
        self.assertEqual(legacy.convert_backup(source)["settings"]["dst"], "off")
        s.update({"dst": "dst", "udst": "udst", "dct": "11"})
        patch = legacy.convert_backup(source)["settings"]
        self.assertNotIn("transition", patch)
        self.assertNotIn("dst", patch)
        del s["udst"]
        self.assertNotIn("dst", legacy.convert_backup(source)["settings"])

    def test_invalid_thresholds_atomic(self):
        for invalid in ("1024", "-1", "10", "1", None, 20):
            source = demo()
            source["nastaveni"]["h"]["brs1"] = invalid
            self.assertNotIn("thresholds", legacy.convert_backup(source)["settings"])
        source = demo()
        del source["nastaveni"]["h"]["brs1"]
        self.assertNotIn("thresholds", legacy.convert_backup(source)["settings"])

    def test_manual_extras_and_partial_values(self):
        source = demo()
        source["profil"] = "1.2"
        forms = source["nastaveni"]
        forms["a1"] = {"at1": "1", "ah1": "8", "am1": "20", "as1": "2", "av1": "31"}
        forms["a0"] = {"at3": "1", "as3": "2", "av3": "30", "avc": "UNKNOWN_PRIVATE_CODE"}
        forms["l"]["led0R"] = "256"
        extras = legacy.convert_backup(source)["extras"]
        self.assertEqual(extras["alarms"], {"1": {"legacyModeCode": 1, "hour": 8, "minute": 20, "soundIndex": 2}})
        self.assertEqual(extras["signal"], {"legacyModeCode": 1, "soundIndex": 2, "volume": 30})
        self.assertNotIn("0", extras["leds"])
        self.assertEqual(extras["leds"]["1"], [10,11,12])
        self.assertNotIn("UNKNOWN_PRIVATE_CODE", legacy.render_preview(legacy.convert_backup(source)))

    def test_secrets_and_unsupported_fields(self):
        source = demo()
        source["secret_value"] = "PRIVATE_ROOT_MARKER"
        source["ip"] = "PRIVATE_IP_MARKER"
        source["mac"] = "PRIVATE_MAC_MARKER"
        source["nastaveni"]["w"] = {"ssid": "PRIVATE_WIFI_MARKER"}
        source["nastaveni"]["s"]["ntpServer"] = "PRIVATE_NTP_MARKER"
        source["nastaveni"]["s"]["PRIVATE_KEY_MARKER"] = "PRIVATE_VALUE_MARKER"
        source["nastaveni"]["s"]["br"] = "PRIVATE_VALUE_2_MARKER"
        source["nastaveni"]["l"]["led3R"] = "PRIVATE_RGB_MARKER"
        preview = legacy.render_preview(legacy.convert_backup(source))
        self.assertNotIn("PRIVATE_", preview)
        self.assertNotIn("ssid", preview)
        self.assertNotIn("ntpServer", preview)

    def test_invalid_envelope(self):
        for malformed in (None, [], {}, {"profil": "2.0"}, {"profil": "1.0", "nastaveni": []},
                          {"format": "in12-import-v1", "settings": {"ntpEnabled": True}}):
            self.assertRaises(legacy.ImportError, legacy.convert_backup, malformed)

    def test_cli_preview_confirmation_and_idempotence(self):
        def cli(*args):
            return subprocess.run([sys.executable, "-X", "utf8", str(ROOT / "tools" / "import_sv12.py"),
                                   *map(str, args)], capture_output=True, encoding="utf-8")
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / "out.json"
            source = Path(temp) / "legacy.json"
            source.write_bytes(FIXTURE.read_bytes())
            original = source.read_bytes()
            preview = cli(source, "--output", output)
            self.assertEqual(preview.returncode, 0, preview.stderr)
            self.assertFalse(output.exists())
            self.assertEqual(json.loads(preview.stdout), legacy.convert_backup(demo()))
            confirmed = cli(source, "--output", output, "--confirm")
            self.assertEqual(confirmed.returncode, 0, confirmed.stderr)
            self.assertEqual(json.loads(output.read_text(encoding="utf-8")), json.loads(preview.stdout))
            first = output.read_bytes()
            self.assertEqual(cli(source, "--output", output, "--confirm").returncode, 0)
            self.assertEqual(output.read_bytes(), first)
            self.assertNotEqual(cli(source, "--output", source, "--confirm").returncode, 0)
            self.assertEqual(source.read_bytes(), original)
            source.write_text('{"profil":"1.0","profil":"1.2","nastaveni":{}}', encoding="utf-8")
            self.assertNotEqual(cli(source, "--output", output, "--confirm").returncode, 0)
            self.assertEqual(output.read_bytes(), first)
            self.assertNotEqual(cli(source, "--confirm").returncode, 0)


if __name__ == "__main__":
    unittest.main()
