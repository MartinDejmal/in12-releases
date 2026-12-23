"""První místní přechod IN-12 HV1.0 SV1.2 na ověřený obraz I.2e."""
import argparse
import ctypes
import getpass
import hashlib
import http.client
import importlib.util
import logging
import ipaddress
import json
import multiprocessing
import os
from pathlib import Path
import re
import secrets
import socket
import struct
import subprocess
import sys
import tempfile
import time
import warnings
from types import SimpleNamespace
from datetime import datetime
from html.parser import HTMLParser
from urllib.parse import urlencode

import build_trial

PRIVATE = tuple(ipaddress.ip_network(block) for block in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16"))
PROFILE = "IN12-HV1.0-TRIAL-I2E-4M1M"
PAGES = {
    "s": {"br", "zo", "ntp", "ho", "dst", "udst", "c2", "dct"},
    "h": {f"brs{i}" for i in range(8)},
    "l": {f"led{i}{c}" for i in range(8) for c in "RGB"},
    "d": {"so", "ao", "st", "dev", "hb", "hl", "hs", "ha1", "ha2", "ha3", "hn"},
    "a0": {"at3", "as3", "av3", "avc"},
    "p": {"pos", "num", "cycle", "tim"},
    **{f"a{i}": {f"{p}{i}" for p in ("at", "ah", "am", "as", "av")} for i in range(1, 4)},
}
CHECKBOXES = {"ntp", "dst", "udst", "c2", "dev", "hb", "hl", "hs", "ha1", "ha2", "ha3", "hn", "avc"}


class TransitionError(ValueError):
    pass


class IdentityError(TransitionError):
    """A different MAC answered on the selected IP."""


class Unreachable(TransitionError):
    """No identity could be established during this read."""


def require(condition, message):
    if not condition:
        raise TransitionError(message)


def address(value):
    peer = ipaddress.IPv4Address(value)
    require(any(peer in block for block in PRIVATE), "Zadejte soukromou IPv4 adresu hodin.")
    return str(peer)


def identity(ip):
    # The original SV1.2 wizard uses Windows SendARP. Read the source
    # interface's actual mask as well, so the gateway is never our peer.
    require(os.name == "nt", "Ověření identity přes SendARP je dostupné ve Windows.")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
        route.connect((ip, 5353))
        source = route.getsockname()[0]
    dst, src = socket.inet_aton(ip), socket.inet_aton(source)
    iphlp = ctypes.windll.iphlpapi
    size = ctypes.c_uint32(0)
    require(iphlp.GetIpAddrTable(None, ctypes.byref(size), 0) == 122 and size.value >= 4,
            "Nepodařilo se zjistit místní podsíť.")
    table = ctypes.create_string_buffer(size.value)
    require(iphlp.GetIpAddrTable(table, ctypes.byref(size), 0) == 0,
            "Nepodařilo se zjistit místní podsíť.")
    count, = struct.unpack_from("<I", table)
    require(count <= (size.value - 4) // 24, "Neplatná tabulka síťových rozhraní.")
    masks = [table[offset+8:offset+12] for offset in range(4, 4 + count*24, 24)
             if table[offset:offset+4] == src]
    require(len(masks) == 1, "Nejednoznačné síťové rozhraní.")
    mask = int.from_bytes(masks[0], "big")
    d, s = int.from_bytes(dst, "big"), int.from_bytes(src, "big")
    require(d != s and d & mask == s & mask and d & ~mask not in (0, 0xffffffff ^ mask),
            "Počítač musí být ve stejné podsíti jako hodiny.")
    length = ctypes.c_uint32(6)
    mac = ctypes.create_string_buffer(8)
    result = iphlp.SendARP(ctypes.c_uint32(int.from_bytes(dst, "little")),
                           ctypes.c_uint32(int.from_bytes(src, "little")), mac, ctypes.byref(length))
    require(result == 0 and length.value == 6 and any(mac.raw[:6]) and not mac.raw[0] & 1,
            "Hodiny neodpovídají v místní síti.")
    return mac.raw[:6].hex()


def web(ip, path, form=None):
    connection = http.client.HTTPConnection(ip, timeout=6)
    try:
        if form is None:
            connection.request("GET", "/" + path, headers={"Cache-Control": "no-cache"})
        else:
            body = urlencode({k: v for k, v in form.items() if v is not None})
            connection.request("POST", "/" + path, body=body,
                               headers={"Content-Type": "application/x-www-form-urlencoded"})
        response = connection.getresponse()
        require(response.status == 200, "Neočekávaný stav HTTP.")
        body = response.read(65536)
        require(len(body) < 65536, "Neznámý formát webu hodin.")
        return body.decode("utf-8"), response.getheader("X-IN12-Profile")
    finally:
        connection.close()


def legacy_page(html):
    return ("Nixie Clock IN-12 Settings" in html and
            re.search(r"NixieIN12 HV1\.0 SV1\.2</p></div></body></?html>\s*$", html) is not None)


class Form(HTMLParser):
    def __init__(self, path):
        super().__init__(convert_charrefs=True)
        self.path = path
        self.forms = 0
        self.active = False
        self.select = None
        self.selected = []
        self.values = {}

    def add(self, name, value):
        require(name in PAGES[self.path] and name not in self.values, "Neznámé nebo duplicitní pole.")
        self.values[name] = value

    def handle_starttag(self, tag, raw):
        attrs = dict(raw)
        if tag == "form":
            require(len(raw) == len(attrs) and attrs.get("action") == "/" + self.path and
                    attrs.get("method") == "POST", "Neznámý formulář.")
            self.forms += 1
            self.active = True
        if tag not in ("select", "option", "input", "textarea", "button"):
            return
        require(self.active and len(raw) == len(attrs), "Neznámý ovládací prvek.")
        require("disabled" not in attrs and tag not in ("textarea", "button"), "Neznámý ovládací prvek.")
        if tag == "select":
            require(self.select is None and attrs.get("name") not in CHECKBOXES and
                    "multiple" not in attrs, "Neznámá volba.")
            self.select = attrs.get("name")
            require(self.select in PAGES[self.path], "Neznámá volba.")
            self.selected = []
        elif tag == "option":
            require(self.select is not None and attrs.get("value") is not None, "Neznámá volba.")
            if "selected" in attrs:
                self.selected.append(attrs["value"])
        else:
            typ, name, value = attrs.get("type"), attrs.get("name"), attrs.get("value")
            require(self.select is None, "Neznámý formulář.")
            if typ == "submit":
                require(not name, "Neznámý ovládací prvek.")
                return
            if name in CHECKBOXES:
                require(typ == "checkbox" and value == name, "Neznámý přepínač.")
                self.add(name, value if "checked" in attrs else None)
            else:
                require(typ == "text" and value is not None, "Neznámé textové pole.")
                self.add(name, value)

    def handle_endtag(self, tag):
        if tag == "select":
            unknown = (self.path == "s" and self.select in ("br", "zo")) or self.path.startswith("a") or self.path == "p"
            require(self.select is not None and (len(self.selected) == 1 or unknown and not self.selected),
                    "Nejednoznačná volba.")
            self.add(self.select, self.selected[0] if self.selected else None)
            self.select = None
        if tag == "form":
            require(self.active and self.select is None, "Neuzavřený formulář.")
            self.active = False


def parse_form(html, path):
    require(legacy_page(html), "Web neodpovídá SV1.2.")
    parser = Form(path)
    parser.feed(html)
    parser.close()
    values = parser.values
    require(parser.forms == 1 and not parser.active and set(values) == PAGES[path],
            "Formulář neodpovídá podporovanému SV1.2.")
    if path == "s":
        require(values["br"] is None or re.fullmatch("[a0-9]", values["br"]), "Neznámý jas.")
        require(values["zo"] is None or re.fullmatch(r"-?\d{1,5}", values["zo"]), "Neznámé pásmo.")
    if path in ("h", "l"):
        maximum = 1024 if path == "h" else 255
        require(all(v is not None and re.fullmatch(r"[0-9]{1,4}", v) and int(v) <= maximum
                    for v in values.values()), "Neznámá číselná hodnota.")
    if path == "d":
        require(all(re.fullmatch(r"[0-9]{1,10}", values[key] or "") for key in ("so", "ao", "st")),
                "Neznámé vývojářské nastavení.")
    return values


class Device:
    def __init__(self, ip):
        self.ip = ip
        self.mac = identity(ip)

    def check(self):
        try:
            actual = identity(self.ip)
        except (OSError, TransitionError):
            raise Unreachable("Identitu hodin se nepodařilo ověřit.") from None
        if actual != self.mac:
            raise IdentityError("Na adrese je jiné zařízení.")

    def get(self, path):
        self.check()
        return web(self.ip, path)

    def form(self, path):
        return parse_form(self.get(path)[0], path)

    def set_developer(self, before, after):
        require(self.form("d") == before, "Vývojářské nastavení se změnilo. Zápis zastaven.")
        if before == after:
            return
        self.check()
        try:
            web(self.ip, "d", after)
        except (OSError, http.client.HTTPException, UnicodeError, TransitionError):
            pass  # The response may be lost after the write. Read back once.
        require(self.form("d") == after, "Nepotvrzená změna Dev mode. Zkontrolujte /d ručně.")

    def enable(self, before):
        self.set_developer(before, dict(before, dev="dev"))

    def restore_developer(self, before):
        current = self.form("d")
        if current == before:
            return
        self.set_developer(dict(before, dev="dev"), before)


def backup(device):
    forms = {path: device.form(path) for path in ("s", "h", "l", "d")}
    omitted = []
    for path in ("a0", "a1", "a2", "a3"):
        try:
            forms[path] = device.form(path)
        except IdentityError:
            raise
        except (OSError, http.client.HTTPException, UnicodeError, TransitionError):
            omitted.append(path)
    # /p is an action form, not persistent settings. Its defaults only
    # describe the available service command; do not carry it to migration.
    try:
        service = device.form("p")
    except IdentityError:
        raise
    except (OSError, http.client.HTTPException, UnicodeError, TransitionError):
        omitted.append("p")
        service = None
    directory = Path(os.environ["LOCALAPPDATA"]) / "IN12" / "Zalohy"
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    file = directory / ("SV12-" + datetime.now().strftime("%Y%m%d-%H%M%S-%f") + ".json")
    content = json.dumps({"profil": "1.2", "ip": device.ip, "mac": device.mac,
                          "nastaveni": forms, "nedostupneFormulare": omitted, "servisniFormular": service},
                         ensure_ascii=False, indent=2) + "\n"
    with file.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(content)
        stream.flush()
        os.fsync(stream.fileno())
    require(file.read_text(encoding="utf-8") == content, "Záloha se nepodařila ověřit.")
    print("Záloha nastavení uložena do", file)
    if omitted:
        print("Nedostupné doplňkové formuláře:", ", ".join("/" + p for p in omitted))
    return forms


def dns_name(packet, cursor, seen=()):
    require(cursor not in seen and len(seen) < 10, "Neplatný odkaz mDNS.")
    labels = []
    while True:
        n = packet[cursor]
        cursor += 1
        if n == 0:
            return ".".join(labels).lower(), cursor
        if n >= 192:
            suffix, _ = dns_name(packet, ((n & 63) << 8) | packet[cursor], seen + (cursor - 1,))
            return ".".join(labels + [suffix]).lower(), cursor + 1
        require(n <= 63 and cursor + n <= len(packet), "Neplatné jméno služby mDNS.")
        labels.append(packet[cursor:cursor+n].decode("ascii"))
        cursor += n


def validate_mdns(packet, ip):
    service, host = "_arduino._tcp.local", "nixiein12.local"
    instance = "nixiein12." + service
    _, flags, questions, answers, authority, additional = struct.unpack_from("!6H", packet)
    require(flags & 0x800f == 0x8000, "Neplatná odpověď mDNS.")
    cursor = 12
    for _ in range(questions):
        _, cursor = dns_name(packet, cursor)
        cursor += 4
    ptr, srv, addr, txt = set(), set(), set(), set()
    for _ in range(answers + authority + additional):
        owner, cursor = dns_name(packet, cursor)
        typ, _, _, length = struct.unpack_from("!HHIH", packet, cursor)
        cursor += 10
        end = cursor + length
        require(end <= len(packet), "Neúplný záznam mDNS.")
        if typ == 12 and owner == service:
            value, finish = dns_name(packet, cursor)
            require(finish == end, "Neúplný záznam PTR.")
            ptr.add(value)
        if typ == 33 and owner == instance:
            require(length >= 7, "Neúplný záznam SRV.")
            value, finish = dns_name(packet, cursor + 6)
            require(finish == end, "Neúplný záznam SRV.")
            srv.add((struct.unpack_from("!H", packet, cursor + 4)[0], value))
        if typ == 1 and owner == host:
            require(length == 4, "Neúplný záznam A.")
            addr.add(socket.inet_ntoa(packet[cursor:end]))
        if typ == 16 and owner == instance:
            while cursor < end:
                n = packet[cursor]
                cursor += 1
                require(cursor + n <= end, "Neúplný záznam TXT.")
                txt.add(packet[cursor:cursor+n])
                cursor += n
        cursor = end
    require(ptr == {instance} and srv == {(8266, host)} and addr == {ip} and
            b'board="ESP8266_NODEMCU"' in txt, "Služba OTA neodpovídá ověřenému SV1.2.")
    auth = {t for t in txt if t.startswith(b"auth_upload=")}
    require(auth in ({b"auth_upload=no"}, {b"auth_upload=yes"}), "Neznámý režim přihlášení ArduinoOTA.")
    return "password" if auth == {b"auth_upload=yes"} else "open"


def advertised(ip):
    # Unicast inquiry, as in the original SV1.2 wizard; no upload invitation.
    query = bytes.fromhex("000000000001000000000000") + b"\x08_arduino\x04_tcp\x05local\0\0\x0c\0\x01"
    for _ in range(3):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.settimeout(1.7)
            sock.connect((ip, 5353))
            sock.send(query)
            try:
                packet = sock.recv(4096)
            except (TimeoutError, ConnectionResetError):
                continue
            try:
                return validate_mdns(packet, ip)
            except (IndexError, struct.error, UnicodeError):
                raise TransitionError("Neplatná odpověď mDNS.") from None
    return None


def sdk_path():
    root = Path(os.environ.get("PLATFORMIO_CORE_DIR") or Path.home() / ".platformio")
    package = root / "packages/framework-arduinoespressif8266"
    config = json.loads((package / "package.json").read_text(encoding="utf-8"))
    sdk = package / "tools/espota.py"
    require(config.get("version") == "3.30102.0" and sdk.is_file(), "Chybí SDK ESP8266 Arduino 3.1.2.")
    return sdk


class PeerConnection:
    """Preserve the final OK even if SDK reads it with the last chunk ACK."""
    def __init__(self, raw, total):
        self.raw, self.total = raw, total
        self.sent = 0
        self.terminal = None

    def sendall(self, data):
        self.raw.sendall(data)
        self.sent += len(data)

    def _terminal(self, data):
        # The legacy reply consists of decimal ACKs followed by OK or ERROR.
        # SDK accepts an isolated O and loops forever on EOF; require full OK.
        while True:
            if re.fullmatch(rb"[0-9]*OK", data):
                return b"OK"
            if b"E" in data or not re.fullmatch(rb"[0-9]*O?", data) or len(data) >= 512:
                raise OSError("Neplatné potvrzení ArduinoOTA.")
            more = self.raw.recv(64)
            if not more:
                raise OSError("Spojení skončilo před potvrzením ArduinoOTA.")
            data += more

    def recv(self, size):
        if self.terminal is not None:
            return self.terminal
        data = self.raw.recv(size)
        if not data:
            raise OSError("Spojení skončilo před potvrzením ArduinoOTA.")
        if size == 32:
            if self.sent == self.total and b"O" in data:
                self.terminal = self._terminal(data)
                return b"0"  # SDK will read the saved full OK in its final loop.
            if not data.isdigit():
                raise OSError("Neočekávané potvrzení bloku ArduinoOTA.")
            return data
        return self._terminal(data)

    def __getattr__(self, name):
        return getattr(self.raw, name)


class PeerSocket:
    """Restrict the original espota client's connected UDP and callback TCP."""
    def __init__(self, raw, ip, port, total=None):
        self.raw, self.ip, self.port, self.total = raw, ip, port, total

    def sendto(self, data, destination):
        if destination != (self.ip, self.port):
            raise OSError("Neočekávaný cíl UDP.")
        self.raw.connect(destination)
        return self.raw.send(data)

    def accept(self):
        connection, peer = self.raw.accept()
        if peer[0] != self.ip:
            connection.close()
            raise OSError("Neočekávané zpětné TCP spojení.")
        return (PeerConnection(connection, self.total) if self.total is not None else connection), peer

    def __getattr__(self, name):
        return getattr(self.raw, name)


def sdk_client(ip, path, secret, sdk, remote_port=8266):
    # Only the SDK module sees the adapter; system socket stays untouched.
    spec = importlib.util.spec_from_file_location("in12_transition_espota", sdk)
    ota = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ota)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
        route.connect((ip, remote_port))
        local = route.getsockname()[0]
    ota.socket = SimpleNamespace(AF_INET=socket.AF_INET, SOCK_DGRAM=socket.SOCK_DGRAM,
                                 SOCK_STREAM=socket.SOCK_STREAM,
                                 socket=lambda *args: PeerSocket(socket.socket(*args), ip, remote_port, Path(path).stat().st_size))
    previous = logging.root.manager.disable
    logging.disable(logging.CRITICAL)
    ota.PROGRESS = True
    try:
        return ota.serve(ip, local, remote_port, 49152 + secrets.randbelow(16384), secret, str(path), ota.FLASH)
    finally:
        logging.disable(previous)


def _sdk_process(ip, path, sdk, secret):
    raise SystemExit(sdk_client(ip, path, secret, sdk))


def upload(ip, image, sdk, secret):
    # The unchanged SDK scans for a sibling .signed file; isolate the verified
    # bytes in a fresh directory. Bound the SDK's wait and invoke it only once.
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "IN12.bin"
        path.write_bytes(image)
        proc = multiprocessing.get_context("spawn").Process(target=_sdk_process, args=(ip, path, sdk, secret))
        proc.start()
        try:
            proc.join(240)
        finally:
            if proc.is_alive():
                proc.terminate()
                proc.join()
        return proc.exitcode == 0


def startup_report(state):
    # Emit only bounded diagnostics from the identified image.
    def code(value):
        return value if isinstance(value, str) and re.fullmatch(r"[a-zA-Z0-9_-]{1,24}", value) else "?"

    def storage(key, prefix):
        mode = code(state.get(key))
        if state.get(prefix + "Geometry") is False:
            return mode + ", chybné rozložení flash"
        if prefix + "Load" in state:
            mode += ", načtení " + code(state.get(prefix + "Load"))
        bank = state.get(prefix + "Bank")
        slots = state.get(prefix + "Slots")
        if (type(bank) is not int or not (0 <= bank <= 64 or bank == 255) or
                not isinstance(slots, list) or len(slots) not in (2, 4)):
            return mode
        free = state.get(prefix + "Free")
        if type(free) is int and 0 <= free <= 65:
            mode += f", volných párů {free}"
        selected = str(bank) if bank != 255 else "žádná"
        return f"{mode}, banka {selected}, sektory " + "/".join(map(code, slots))

    return (f"Start {code(state.get('bootId'))} · nastavení {storage('storage', 'clock')} · "
            f"budíky {storage('alertStorage', 'alert')} · RTC {code(state.get('rtcRead'))} "
            f"({code(state.get('rtcCalendarBus'))}/{code(state.get('rtcStatusBus'))}) · "
            f"inicializace {code(state.get('rtcAutoInit'))}")


def observe(device, digest, *, timeout=1370):
    deadline = time.monotonic() + timeout
    seen_trial = False
    last_report = None
    last = "unknown"
    while time.monotonic() < deadline:
        try:
            body, profile = device.get("debug")
            if profile == PROFILE:
                state = json.loads(body)
                if (not isinstance(state, dict) or state.get("build") not in ("2.0-lab", "2.0.1", "2.0.2", "2.0.3") or state.get("imageSha256") != digest or
                        type(state.get("trialConfirmed")) is not bool):
                    return "mismatch"
                seen_trial = True
                report = startup_report(state)
                if report != last_report:
                    print(report, flush=True)
                    last_report = report
                if state["trialConfirmed"] and state.get("ota") == "local":
                    return "confirmed"
        except IdentityError:
            return "mismatch"
        except (OSError, http.client.HTTPException, UnicodeError, TransitionError, ValueError):
            pass
        try:
            if legacy_page(device.get("s")[0]):
                last = "legacy"
                if seen_trial:
                    return "returned"
            else:
                last = "unknown"
        except IdentityError:
            return "mismatch"
        except (OSError, http.client.HTTPException, UnicodeError, TransitionError):
            last = "unknown"
        time.sleep(3)
    return last


def run(ip, send):
    device = Device(ip)
    forms = backup(device)
    print("Web odpovídá NixieIN12 HV1.0 SV1.2.")
    if not send:
        print("Čtecí kontrola hotová. Hodiny nebyly přenastaveny.")
        return 0
    require(sys.stdin.isatty(), "Pro zápis je nutný interaktivní terminál.")
    sdk = sdk_path()
    image = build_trial.verified_transition()
    size = int.from_bytes(image[0x1010:0x1014], "little")
    require(0x1020 <= size <= len(image), "Neplatná délka zkušební aplikace.")
    digest = hashlib.sha256(image[:size]).hexdigest()
    print(f"Ověřený přechodový obraz {len(image)} B, SHA-256 {hashlib.sha256(image).hexdigest()}")
    print("Přechod očekává HV1.0 s 4 MiB flash. Tato opravená sestava zatím nebyla fyzicky ověřena.")
    print("Při přepisu sektoru 0 neodpojujte napájení. Dev mode vystaví OTA bez hesla.")
    require(input("Po kontrole zařízení, zálohy a napájení zadejte I2E: ").strip() == "I2E",
            "Přechod zrušen.")
    # Check the captured settings again before allowing any mutation.
    for path, old in forms.items():
        require(device.form(path) == old, "Nastavení se mezitím změnilo. Přechod zastaven.")
    upload_attempted = False
    confirmed = False
    try:
        device.enable(forms["d"])
        device.check()
        if not advertised(ip):
            print("Uložení Dev mode potvrzeno. Je potřeba odpojit na několik sekund napájení a znovu zapnout.")
            require(input("Až původní SV1.2 naběhne, zadejte HOTOVO: ").strip() == "HOTOVO",
                    "Přechod zrušen.")
        require(device.form("d") == dict(forms["d"], dev="dev"), "Dev mode nebo jeho nastavení se změnilo.")
        device.check()
        mode = advertised(ip)
        require(mode in ("open", "password"), "ArduinoOTA na adrese hodin nebyla ověřena.")
        secret = ""
        if mode == "password":
            with warnings.catch_warnings():
                warnings.simplefilter("error", getpass.GetPassWarning)
                secret = getpass.getpass("Heslo ArduinoOTA: ")
            require(bool(secret), "Chybí heslo ArduinoOTA.")
        device.check()
        print("Odesílám jeden přenos SDK ArduinoOTA. Neodpojujte napájení.")
        upload_attempted = True
        try:
            ack = upload(ip, image, sdk, secret)
        except (OSError, RuntimeError, KeyboardInterrupt):
            ack = False
        print("SDK potvrdilo přenos." if ack else "SDK přenos nepotvrdilo. Zjišťuji stav pouze čtením.")
        result = observe(device, digest)
        if result == "confirmed":
            confirmed = True
            print("Potvrzená 2.0 s očekávaným otiskem aplikace a trialConfirmed=true.")
            return 0
        messages = {
            "returned": "Po pozorovaném startu 2.0 se znovu objevil původní web SV1.2.",
            "legacy": "Web SV1.2 je dostupný. Nelze rozlišit neprovedený zápis a automatický návrat.",
            "mismatch": "Běží neočekávaný obraz nebo stav 2.0.",
            "unknown": "Výsledek zůstal neověřený. Zkontrolujte napájení, DHCP a dostupnost hodin.",
        }
        print(messages[result], file=sys.stderr)
        return 1
    finally:
        if not upload_attempted and forms["d"]["dev"] is None:
            try:
                device.restore_developer(forms["d"])
                print("Původní Dev mode obnoven. Restartujte napájení a ověřte vypnutí OTA.")
            except (OSError, http.client.HTTPException, UnicodeError, TransitionError):
                print("Obnovu Dev mode se nepodařilo potvrdit. Zkontrolujte /d a restartujte napájení.", file=sys.stderr)
        elif upload_attempted and not confirmed:
            print("Přenos neopakujte. Je-li dostupné SV1.2, porovnejte zálohu a na /d obnovte původní Dev mode.",
                  file=sys.stderr)
            print("Po ruční změně Dev mode uložte, restartujte napájení a ověřte stav služby OTA.",
                  file=sys.stderr)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ip", help="Soukromá IPv4 adresa hodin")
    parser.add_argument("--send", action="store_true", help="Výslovně povolit přípravu a první OTA přenos po potvrzení")
    args = parser.parse_args(argv)
    try:
        return run(address(args.ip), args.send)
    except TransitionError as exc:
        print(str(exc), file=sys.stderr)
    except (OSError, http.client.HTTPException, UnicodeError, ValueError, RuntimeError, subprocess.SubprocessError, EOFError, KeyboardInterrupt, getpass.GetPassWarning):
        print("Průvodce nedokončen. Ověřte lokální podklady a aktuální stav hodin.", file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
