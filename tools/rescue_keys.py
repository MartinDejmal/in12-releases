"""Generate private IN-12 rescue credentials and an ignored build header.

Build integration imports generate_rescue_keys(root). No credential is printed.
"""

import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import tempfile


MAX_KEY_FILE_BYTES = 4096


class RescueKeyError(ValueError):
    """Credential file cannot safely be used or generated. Never contains data."""


def _unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise RescueKeyError("Duplicitní položka v local/rescue.json; soubor nebyl přepsán.")
        result[key] = value
    return result


def _valid_keys(value):
    return (isinstance(value, dict) and set(value) == {"rescueKey", "apPassword"}
            and isinstance(value["rescueKey"], str)
            and re.fullmatch(r"[0-9a-f]{32}", value["rescueKey"]) is not None
            and isinstance(value["apPassword"], str)
            and re.fullmatch(r"[0-9a-f]{20}", value["apPassword"]) is not None)


def _read_keys(path):
    if path.is_symlink() or not path.is_file():
        raise RescueKeyError("local/rescue.json musí být běžný místní soubor.")
    try:
        with path.open("rb") as stream:
            data = stream.read(MAX_KEY_FILE_BYTES + 1)
        if len(data) > MAX_KEY_FILE_BYTES:
            raise RescueKeyError("local/rescue.json je příliš velký; soubor nebyl přepsán.")
        value = json.loads(data.decode("utf-8"), object_pairs_hook=_unique_object)
    except (UnicodeError, json.JSONDecodeError, RecursionError):
        raise RescueKeyError("Neplatný local/rescue.json; soubor nebyl přepsán.") from None
    if not _valid_keys(value):
        raise RescueKeyError("Neplatné údaje v local/rescue.json; soubor nebyl přepsán.")
    return value


def _load_or_create(path):
    # Explicit exclusive create: no invalid, empty, or unknown existing file is
    # ever replaced. If an initial write is interrupted, subsequent builds fail
    # closed and the original partial file remains for manual recovery.
    try:
        descriptor = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    except FileExistsError:
        return _read_keys(path)
    with os.fdopen(descriptor, "w", encoding="utf-8", newline="\n") as stream:
        value = {"rescueKey": secrets.token_hex(16), "apPassword": secrets.token_hex(10)}
        json.dump(value, stream, indent=2)
        stream.write("\n")
        stream.flush()
        os.fsync(stream.fileno())
    return value


def _header_content(value):
    digest = hashlib.sha256(value["rescueKey"].encode("ascii")).hexdigest()
    return ("#pragma once\n#include <Arduino.h>\nnamespace in12 {\n"
            f'static const char rescueKeyHash[] PROGMEM = "{digest}";\n'
            f'static const char rescueApPassword[] PROGMEM = "{value["apPassword"]}";\n'
            "}\n")


def _within(root, relative):
    target = root / relative
    # Reject redirection even when a symlink points inside the same repository.
    if target.resolve() != target:
        raise RescueKeyError("Cesta k lokálním údajům nesmí být přesměrovaná.")
    return target


def _write_header(path, content):
    if path.is_symlink():
        raise RescueKeyError("Cesta k lokálnímu sestavení nesmí být přesměrovaná.")
    if path.exists() and path.read_bytes() == content.encode("ascii"):
        return
    temp = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="ascii", newline="\n",
                                         dir=path.parent, delete=False) as stream:
            temp = Path(stream.name)
            stream.write(content)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temp, path)
    finally:
        if temp is not None and temp.exists():
            temp.unlink()


def generate_rescue_keys(root):
    """Ensure private credentials exist; update the ignored PROGMEM header.

    Return only the header path. Do not return or log either credential.
    """
    root = Path(root).resolve()
    private_dir = _within(root, "local")
    generated_dir = _within(root, ".pio/generated")
    private_dir.mkdir(mode=0o700, exist_ok=True)
    generated_dir.mkdir(parents=True, mode=0o700, exist_ok=True)
    key_file = _within(root, "local/rescue.json")
    value = _load_or_create(key_file)
    header = _within(root, ".pio/generated/rescue_keys.h")
    _write_header(header, _header_content(value))
    return header
