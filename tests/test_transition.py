import sys
import unittest
from unittest.mock import patch, Mock
import json
from pathlib import Path
import tempfile
import struct
import os

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import transition as t


IP = "192.168.10.22"
MAC = "021122334455"
FOOTER = "NixieIN12 HV1.0 SV1.2</p></div></body><html>"
DEV = {"so": "1", "ao": "1", "st": "60", **{k: None for k in ("dev", "hb", "hl", "hs", "ha1", "ha2", "ha3", "hn")}}


def page(path, fields):
    elements = []
    for key, value in fields.items():
        if key in t.CHECKBOXES:
            checked = ' checked="checked"' if value else ""
            elements.append(f'<input type="checkbox" name="{key}" value="{key}"{checked}>')
        elif path == "s" and key in ("br", "zo", "dct"):
            checked = ' selected="selected"' if value is not None else ""
            elements.append(f'<select name="{key}"><option value="{value or 0}"{checked}>0</option></select>')
        else:
            elements.append(f'<input type="text" name="{key}" value="{value}">')
    return f'Nixie Clock IN-12 Settings<form action="/{path}" method="POST">' + "".join(elements) + "</form>" + FOOTER


def dnsname(s):
    return b"".join(bytes([len(label)]) + label.encode() for label in s.split(".")) + b"\0"


def rr(name, kind, value):
    return dnsname(name) + struct.pack("!HHIH", kind, 1, 120, len(value)) + value


def mdns(ip=b"\xc0\xa8\x0a\x16", auth=b"auth_upload=no"):
    service = "_arduino._tcp.local"
    instance = "nixiein12." + service
    host = "nixiein12.local"
    txt = [b'board="ESP8266_NODEMCU"', auth]
    return (struct.pack("!6H", 0, 0x8400, 0, 4, 0, 0) +
            rr(service, 12, dnsname(instance)) +
            rr(instance, 33, struct.pack("!HHH", 0, 0, 8266) + dnsname(host)) +
            rr(instance, 16, b"".join(bytes([len(s)]) + s for s in txt)) +
            rr(host, 1, ip))


class TransitionTests(unittest.TestCase):
    def test_address(self):
        self.assertEqual(t.address(IP), IP)
        for value in ("127.0.0.1", "8.8.8.8", "192.168.1.1:80", "localhost"):
            with self.assertRaises(ValueError):
                t.address(value)

    def test_form_strict_and_unknown_select(self):
        self.assertEqual(t.parse_form(page("d", DEV), "d"), DEV)
        settings = {"br": None, "zo": None, "dct": "10", "ho": "demo", "c2": "c2",
                    "ntp": None, "dst": None, "udst": None}
        self.assertEqual(t.parse_form(page("s", settings), "s"), settings)
        for html in (page("d", DEV).replace("SV1.2", "SV1.0"),
                     page("d", DEV).replace('name="dev"', 'name="hn"'),
                     page("d", DEV).replace('action="/d"', 'action="/s"'),
                     page("d", DEV).replace(FOOTER, 'NixieIN12 HV1.0 SV1.2')):
            with self.assertRaises(t.TransitionError):
                t.parse_form(html, "d")

    def test_malformed_mdns_and_auth(self):
        self.assertEqual(t.validate_mdns(mdns(), IP), "open")
        self.assertEqual(t.validate_mdns(mdns(auth=b"auth_upload=yes"), IP), "password")
        for packet in (mdns(ip=b"\xc0\xa8\x0a\x17"), mdns(auth=b"auth_upload=maybe")):
            with self.assertRaises(t.TransitionError):
                t.validate_mdns(packet, IP)

    def test_peer_socket(self):
        raw = Mock()
        adapter = t.PeerSocket(raw, IP, 8266)
        adapter.sendto(b"foo", (IP, 8266))
        raw.connect.assert_called_once_with((IP, 8266))
        raw.send.assert_called_once_with(b"foo")
        with self.assertRaises(OSError):
            adapter.sendto(b"foo", ("192.168.10.23", 8266))
        peer = Mock()
        raw.accept.return_value = (peer, ("192.168.10.23", 1234))
        with self.assertRaises(OSError):
            adapter.accept()
        peer.close.assert_called_once()
        raw.accept.return_value = (peer, (IP, 1234))
        self.assertEqual(adapter.accept(), (peer, (IP, 1234)))

    def test_terminal_ack_combined_split_and_eof(self):
        for responses in ([b"42OK"], [b"O", b"K"], [b"42", b"O", b"K"]):
            raw = Mock()
            raw.recv.side_effect = responses
            connection = t.PeerConnection(raw, 4)
            connection.sendall(b"data")
            connection.recv(32)
            self.assertEqual(connection.recv(64), b"OK")
        for responses in ([b"42", b""], [b"O", b""], [b"ERROR"]):
            raw = Mock()
            raw.recv.side_effect = responses
            connection = t.PeerConnection(raw, 4)
            connection.sendall(b"data")
            with self.assertRaises(OSError):
                connection.recv(32)
                connection.recv(64)

    def test_identity_change_prevents_post(self):
        with patch.object(t, "identity", side_effect=[MAC, "021122334466"]), patch.object(t, "web") as web:
            dev = t.Device(IP)
            with self.assertRaises(t.IdentityError):
                dev.enable(DEV)
            web.assert_not_called()

    def test_dev_mode_indeterminate_post_read_back_and_restore(self):
        actual = dict(DEV)

        def web(ip, path, form=None):
            if form is not None:
                actual.update(form)
                raise OSError()
            return page("d", actual), None

        with patch.object(t, "identity", return_value=MAC), patch.object(t, "web", side_effect=web) as request:
            dev = t.Device(IP)
            dev.enable(DEV)
            self.assertEqual(actual["dev"], "dev")
            dev.restore_developer(DEV)
            self.assertEqual(actual, DEV)
            self.assertEqual(sum(len(c.args) == 3 for c in request.call_args_list), 2)

    def test_default_backup_never_changes_device(self):
        fake = Mock(ip=IP, mac=MAC)
        fake.form.side_effect = lambda path: {"dev": None} if path == "d" else {}
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, {"LOCALAPPDATA": tmp}), \
                patch.object(t, "Device", return_value=fake), patch.object(t, "upload") as upload, \
                patch.object(t.build_trial, "verified_transition", create=True) as image:
            self.assertEqual(t.run(IP, False), 0)
            backup, = Path(tmp).rglob("*.json")
            self.assertEqual(json.loads(backup.read_text(encoding="utf-8"))["profil"], "1.2")
            fake.enable.assert_not_called()
            image.assert_not_called()
            upload.assert_not_called()

    def test_cancellation_and_no_second_upload(self):
        fake = Mock(ip=IP, mac=MAC)
        fake.form.side_effect = lambda path: DEV if path == "d" else {}
        image = bytearray(0x1020)
        image[0x1010:0x1014] = len(image).to_bytes(4, "little")
        with patch.object(t, "Device", return_value=fake), \
                patch.object(t, "backup", return_value={"d": DEV}), \
                patch.object(t.sys.stdin, "isatty", return_value=True), \
                patch.object(t, "sdk_path"), patch.object(t.build_trial, "verified_transition", return_value=bytes(image), create=True), \
                patch.object(t, "upload", return_value=False) as upload, \
                patch.object(t, "observe", return_value="unknown") as observe, \
                patch.object(t, "advertised", return_value=None), patch("builtins.input", side_effect=["I2E", "CANCEL"]):
            with self.assertRaises(t.TransitionError):
                t.run(IP, True)
            fake.restore_developer.assert_called_once_with(DEV)
            upload.assert_not_called()
            observe.assert_not_called()

            fake.reset_mock()
            fake.form.side_effect = [DEV, dict(DEV, dev="dev")]
            with patch.object(t, "advertised", return_value="open"), patch("builtins.input", return_value="I2E"):
                self.assertEqual(t.run(IP, True), 1)
            upload.assert_called_once()
            observe.assert_called_once()
            fake.restore_developer.assert_not_called()

    def test_startup_report(self):
        data = {"bootId": "1234abcd", "storage": "flash", "clockBank": 1,
                "clockSlots": ["foreign", "blank", "committed", "blank"],
                "alertStorage": "blocked", "alertBank": 255,
                "alertSlots": ["ioError", "blank", "unchecked", "unchecked"],
                "rtcRead": "osf", "secret": "never-print"}
        report = t.startup_report(data)
        self.assertIn("chybné rozložení", t.startup_report(dict(data, clockGeometry=False)))
        self.assertIn("načtení corrupt", t.startup_report(dict(data, clockLoad="corrupt")))
        current = t.startup_report(dict(data, clockBank=64, clockSlots=["blank","blank"],
                                        clockFree=1, rtcAutoInit="waitingForNtp"))
        self.assertIn("volných párů 1, banka 64, sektory blank/blank", current)
        self.assertIn("inicializace waitingForNtp", current)
        self.assertIn("banka 1", report)
        self.assertIn("foreign/blank/committed/blank", report)
        self.assertIn("banka žádná", report)
        self.assertIn("RTC osf", report)
        self.assertNotIn("never-print", report)
        self.assertNotIn("escape", t.startup_report(dict(data, rtcRead="\nescape")))

    def test_observe_return_and_confirmation(self):
        dev = Mock()
        digest = "f"*64
        pending = json.dumps({"build": "2.0-lab", "imageSha256": digest, "trialConfirmed": False, "ota": "disabled"})
        confirmed = json.dumps({"build": "2.0.1", "imageSha256": digest, "trialConfirmed": True, "ota": "local"})
        dev.get.side_effect = [(pending, t.PROFILE), ("", None), (confirmed, t.PROFILE)]
        with patch.object(t.time, "sleep"):
            self.assertEqual(t.observe(dev, digest, timeout=1), "confirmed")
        dev.get.side_effect = [(pending, t.PROFILE), ("Nixie Clock IN-12 Settings" + FOOTER, None)]
        self.assertEqual(t.observe(dev, digest, timeout=1), "returned")
        dev.get.side_effect = [(confirmed, t.PROFILE)]
        self.assertEqual(t.observe(dev, "a"*64, timeout=1), "mismatch")
        dev.get.side_effect = t.IdentityError()
        self.assertEqual(t.observe(dev, digest, timeout=1), "mismatch")

if __name__ == "__main__":
    unittest.main()
