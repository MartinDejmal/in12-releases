"""Check a local IN-12 image. Only --send starts the original ESP8266 espota client."""
import argparse
import getpass
import hashlib
import importlib.util
import ipaddress
import multiprocessing
import os
from pathlib import Path
import re
import secrets
import socket
import sys
import tempfile
import warnings

LEGACY = "0fd3e2eb24ff50f9ab94d9d61802823ef9aff06920af9273992b4db982358415"
MAX_SIZE = 1044464
MARKER = b"IN12-HV1.0-LOCAL-I1-LAB-4M1M\0"


def inspect_image(path):
    if path.suffix.lower() != ".bin" or not path.is_file() or path.stat().st_size > MAX_SIZE:
        raise ValueError("Je potřeba místní BIN v podporované velikosti.")
    image = path.read_bytes()
    digest = hashlib.sha256(image).hexdigest()
    if digest == LEGACY and len(image) == 495920:
        return image, digest, "sv12"
    if (len(image) < 0x1020 or len(image) > MAX_SIZE or len(image) % 16 or
            image[:4] != bytes.fromhex("e9020240") or
            image[4096:4100] != bytes.fromhex("e9050240") or
            int.from_bytes(image[0x1010:0x1014], "little") != len(image) or MARKER not in image[4096:]):
        raise ValueError("Nesprávný profil IN-12 nebo neznámý obraz SV1.2.")
    return image, digest, "lab"


def client(ip, path, secret, sdk):
    # Load the pinned local tool from PlatformIO, no shell and no secret in argv.
    sys.path.insert(0, str(sdk.parent))
    spec = importlib.util.spec_from_file_location("in12_espota", sdk)
    ota = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ota)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
        route.connect((ip, 8266))
        local = route.getsockname()[0]
    ota.PROGRESS = True
    raise SystemExit(ota.serve(ip, local, 8266, 49152 + secrets.randbelow(16384),
                               secret, str(path), ota.FLASH))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path)
    parser.add_argument("--send", metavar="IP", help="Přenos do spárovaných hodin v místní síti")
    args = parser.parse_args()
    image, digest, target = inspect_image(args.bin)
    print(f"{target} · {len(image)} B · SHA-256 {digest}")
    if not args.send:
        print("Pouze kontrola souboru. Síť nebyla použita.")
        return 0
    peer = ipaddress.IPv4Address(args.send)
    if not any(peer in ipaddress.ip_network(block) for block in ("192.168.0.0/16","10.0.0.0/8","172.16.0.0/12")):
        raise ValueError("Zadejte soukromou IPv4 adresu hodin.")
    sdk = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home()/".platformio")) / "packages/framework-arduinoespressif8266/tools/espota.py"
    if not sdk.is_file() or not sys.stdin.isatty():
        raise ValueError("Je potřeba PlatformIO s jádrem ESP8266 a interaktivní terminál.")
    print("Ověřte shodu SHA-256 s webem a otevřete okno ArduinoOTA ze stejného PC.")
    if input(f"Pro zápis na {peer} potvrďte cíl zadáním {target} ").strip() != target:
        raise ValueError("Přenos zrušen.")
    with warnings.catch_warnings():
        warnings.simplefilter("error", getpass.GetPassWarning)
        secret = getpass.getpass("Jednorázové heslo z hodin ")
    if not re.fullmatch("[0-9a-f]{24}", secret):
        raise ValueError("Neplatný formát hesla.")
    # A private copy prevents espota from silently using a sibling .signed file.
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory)/"IN12.bin"
        path.write_bytes(image)
        proc = multiprocessing.get_context("spawn").Process(target=client,args=(str(peer),path,secret,sdk))
        proc.start()
        try:
            proc.join(135)
        finally:
            if proc.is_alive():
                proc.terminate()
                proc.join()
        if proc.exitcode != 0:
            print("Výsledek nepotvrzen. Před dalším pokusem ověřte stav hodin.", file=sys.stderr)
            return 1
    print("Přenos potvrzen. Ověřte nový start ve webové správě.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, getpass.GetPassWarning, EOFError) as error:
        sys.exit(str(error))
