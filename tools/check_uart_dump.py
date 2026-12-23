"""Offline only. Compare independent full ESP8266 reads without exposing contents."""
import argparse
import hashlib
from pathlib import Path

SIZE = 0x400000


def compare(paths, expected=None):
    if len(paths) not in (2, 3):
        raise ValueError("Je potřeba dvojice čtení A, B a volitelně čtení C po obnově.")
    if len(paths) == 3 and not expected:
        raise ValueError("Pro obnovu zadejte původní SHA-256 z protokolu.")
    first = None
    for i, path in enumerate(paths):
        if not path.is_file() or path.stat().st_size != SIZE:
            raise ValueError("Každé čtení musí mít přesně 4 MiB.")
        if any(path.samefile(other) for other in paths[:i]):
            raise ValueError("Opakovaný soubor není další čtení.")
        data = path.read_bytes()
        if len(data) != SIZE or data[:1] != b"\xe9" or not 1 <= data[1] <= 16:
            raise ValueError("Chybí očekávaná hlavička ESP8266. Prověřte obsah a profil.")
        if i == 0:
            first = data
            digest = hashlib.sha256(data).hexdigest()
            if expected and digest != expected.lower():
                raise ValueError("Neshoda s původním SHA-256.")
        elif first != data:
            offset = next(n for n, pair in enumerate(zip(first, data)) if pair[0] != pair[1])
            raise ValueError(f"Neshoda čtení {chr(65+i)} od adresy 0x{offset:06x}.")
    return digest


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reads", nargs="+", type=Path)
    parser.add_argument("--expected", help="Původní SHA-256 celých 4 MiB")
    args = parser.parse_args()
    try:
        print("Shoda celých 4 MiB. SHA-256", compare(args.reads, args.expected))
        print("Původ čtení, správnou desku a funkční start ověřte zvlášť.")
    except (OSError, ValueError) as error:
        parser.exit(1, f"STOP: {error}\n")
