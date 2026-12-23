"""Offline, allowlisted converter of the IN12 upgrade wizard's form backup."""

import argparse
import json
import os
import re
import sys
import tempfile
from pathlib import Path


MAX_INPUT_BYTES = 1024 * 1024
FORMAT = "in12-import-v1"


class ImportError(ValueError):
    """An invalid input envelope. Diagnostics intentionally omit input values."""


def _unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ImportError("Vstup obsahuje duplicitní klíč JSON.")
        result[key] = value
    return result


def _reject_constant(_):
    raise ImportError("Neplatná číselná konstanta JSON.")


def _read_backup(path):
    with Path(path).open("rb") as stream:
        raw = stream.read(MAX_INPUT_BYTES + 1)
    if len(raw) > MAX_INPUT_BYTES:
        raise ImportError("Záloha je příliš velká.")
    try:
        return json.loads(raw.decode("utf-8-sig"), object_pairs_hook=_unique_object,
                          parse_constant=_reject_constant)
    except (UnicodeError, json.JSONDecodeError, RecursionError):
        raise ImportError("Záloha není platný JSON v UTF-8.") from None


def _integer(value, low, high, *, signed=False):
    # The wizard serializes form values as strings, not native JSON numbers.
    pattern = r"-?[0-9]{1,6}" if signed else r"[0-9]{1,6}"
    if not isinstance(value, str) or re.fullmatch(pattern, value) is None:
        return None
    n = int(value)
    return n if low <= n <= high else None


class _Preview:
    def __init__(self):
        self.settings = {}
        self.warnings = []
        self.extras = {}

    def warn(self, message):
        self.warnings.append(message)

    def section(self, forms, name, allowed, required=False):
        if name not in forms:
            if required:
                self.warn(f"Chybí formulář /{name}; jeho nastavení se nepřenáší.")
            return {}
        if not isinstance(forms[name], dict):
            self.warn(f"Formulář /{name} má neplatný formát.")
            return {}
        content = forms[name]
        if set(content) - allowed:
            self.warn(f"Ve formuláři /{name} jsou další pole, která se nepřenášejí.")
        return content

    def checkbox(self, section, source, required=True):
        if source not in section:
            if required:
                self.warn(f"Chybí přepínač {source}; jeho stav zůstane beze změny.")
            return None
        value = section[source]
        if value is None:
            return False
        if value == source:
            return True
        self.warn(f"Neplatná volba {source}; její stav zůstane beze změny.")
        return None

    def form_int(self, section, source, low, high):
        if source not in section:
            self.warn(f"Chybí pole {source}; jeho hodnota se nepřenáší.")
            return None
        number = _integer(section[source], low, high)
        if number is None:
            self.warn(f"Neplatná hodnota {source}; její hodnota se nepřenáší.")
        return number

    def result(self):
        return {"format": FORMAT, "settings": self.settings, "warnings": self.warnings, "extras": self.extras}


def convert_backup(root):
    """Return a deterministic, sanitized preview. Never modify the source object."""
    if not isinstance(root, dict) or root.get("profil") not in ("1.0", "1.2"):
        raise ImportError("Podporován je profil 1.0 průvodce nebo výslovně označený snímek 1.2.")
    forms = root.get("nastaveni")
    if not isinstance(forms, dict):
        raise ImportError("Chybí objekt nastaveni.")
    p = _Preview()
    profile = root["profil"]
    allowed_sections = {"s", "h", "l", "a0", "a1", "a2", "a3"}
    if set(forms) - allowed_sections:
        p.warn("Další formuláře se nepřenášejí.")
    if set(root) - {"profil", "nastaveni"}:
        p.warn("Identifikátory a další metadata zálohy jsou vynechány.")

    old_settings = {"br", "zo", "ntp", "dev"}
    newer_settings = {"br", "zo", "ntp", "ho", "dst", "udst", "c2", "dct"}
    s = p.section(forms, "s", old_settings if profile == "1.0" else newer_settings, required=True)
    br = s.get("br")
    if br == "a":
        p.settings["autoBrightness"] = True
    elif isinstance(br, str) and re.fullmatch(r"[0-9]", br):
        p.settings["brightness"] = int(br) or 10
        p.settings["autoBrightness"] = False
    else:
        p.warn("Jas br chybí nebo nemá potvrzenou volbu; jas se nepřenáší.")
    seconds = _integer(s.get("zo"), -840 * 60, 840 * 60, signed=True)
    if seconds is not None and seconds % 60 == 0:
        p.settings["offsetMinutes"] = seconds // 60
    else:
        p.warn("Časový posun zo chybí nebo nelze beze ztráty převést na celé minuty.")
    ntp = p.checkbox(s, "ntp")
    if ntp is not None:
        p.settings["ntpEnabled"] = ntp
    p.warn("Adresa NTP serveru ani báze RTC nejsou součástí doložených formulářů; zůstávají beze změny.")

    if profile == "1.0":
        p.warn("Profil 1.0 nedokládá volbu DST, formát 12/24 hodin ani přechod číslic.")
        if "dev" in s:
            p.warn("Dev mode se nepřenáší.")
    else:
        hour24 = p.checkbox(s, "c2")
        if hour24 is not None:
            p.settings["hour24"] = hour24
        eu = p.checkbox(s, "dst")
        us = p.checkbox(s, "udst")
        if eu is not None and us is not None:
            if eu and us:
                p.warn("Obě volby DST jsou současně aktivní; pravidlo se nepřenáší.")
            else:
                p.settings["dst"] = "eu" if eu else "us" if us else "off"
        effect = p.form_int(s, "dct", 0, 120)
        if effect is not None:
            if effect % 10 == 0:
                p.settings["transition"] = effect // 10
            else:
                p.warn("Přechod dct není násobek deseti; přechod se nepřenáší.")
        if "ho" in s:
            p.warn("Název přístupového bodu se nepřenáší.")

    h = p.section(forms, "h", {f"brs{i}" for i in range(8)}, required=True)
    thresholds = [_integer(h.get(f"brs{i}"), 0, 1023) for i in range(8)]
    if all(value is not None for value in thresholds) and all(a < b for a, b in zip(thresholds, thresholds[1:])):
        p.settings["thresholds"] = ",".join(str(value) for value in thresholds)
    else:
        p.warn("Osm prahů ADC musí být úplných, přísně vzestupných a v rozsahu 0–1023; pole se nepřenáší.")

    l = p.section(forms, "l", {f"led{i}{channel}" for i in range(8) for channel in "RGB"}, required=True)
    leds = {}
    for i in range(8):
        channels = [_integer(l.get(f"led{i}{channel}"), 0, 255) for channel in "RGB"]
        if all(value is not None for value in channels):
            leds[str(i)] = channels
        elif l:
            p.warn(f"LED {i} nemá potvrzené všechny tři RGB složky; tato barva se nepřenáší.")
    if leds:
        p.extras["leds"] = leds
        p.warn("Barvy LED jsou pouze v extras pro samostatnou kontrolu a ruční migraci.")

    alarms = {}
    for i in range(1, 4):
        name = f"a{i}"
        if name not in forms:
            continue
        keys = {f"{prefix}{i}" for prefix in ("at", "ah", "am", "as", "av")}
        alarm = p.section(forms, name, keys)
        values = {}
        for prefix, field, limit in (("at", "legacyModeCode", 2), ("ah", "hour", 23),
                                     ("am", "minute", 59), ("as", "soundIndex", 65535), ("av", "volume", 30)):
            value = p.form_int(alarm, f"{prefix}{i}", 0, limit)
            if value is not None:
                values[field] = value
        if values:
            alarms[str(i)] = values
    if alarms:
        p.extras["alarms"] = alarms
        p.warn("Budíky jsou pouze v extras; ověřte neznámou vazbu zvukových stop, dny a kódy režimů před použitím.")
    if "a0" in forms:
        signal = p.section(forms, "a0", {"at3", "as3", "av3", "avc"})
        fields = {}
        for key, field, limit in (("at3", "legacyModeCode", 60), ("as3", "soundIndex", 65535), ("av3", "volume", 30)):
            value = p.form_int(signal, key, 0, limit)
            if value is not None:
                fields[field] = value
        if fields:
            p.extras["signal"] = fields
            p.warn("Oznámení je pouze v extras; kód intervalu vyžaduje ověření.")
        if "avc" in signal:
            p.warn("Význam avc není doložený; hodnota se nepřenáší.")
    if profile == "1.0" and not alarms and "a0" not in forms:
        p.warn("Původní záloha průvodce neobsahuje budíky ani oznámení.")
    return p.result()


def render_preview(preview):
    return json.dumps(preview, ensure_ascii=False, indent=2, sort_keys=True) + "\n"


def _write_confirmed(source, output, text):
    source, output = Path(source), Path(output)
    if source.resolve() == output.resolve() or (output.exists() and os.path.samefile(source, output)):
        raise ImportError("Výstup musí být jiný soubor než původní záloha.")
    pending = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n", delete=False,
                                         dir=output.parent) as stream:
            pending = Path(stream.name)
            stream.write(text)
        os.replace(pending, output)
    finally:
        if pending is not None and pending.exists():
            pending.unlink()


def main(argv=None):
    parser = argparse.ArgumentParser(description="Místní náhled převodu zálohy IN-12 do firmwaru 2.0.")
    parser.add_argument("backup", type=Path, help="Původní JSON záloha")
    parser.add_argument("--output", type=Path, help="Soubor pro webový import")
    parser.add_argument("--confirm", action="store_true", help="Výslovně potvrdit zápis výstupu po kontrole náhledu")
    args = parser.parse_args(argv)
    if args.confirm and args.output is None:
        parser.error("--confirm vyžaduje --output")
    try:
        preview = render_preview(convert_backup(_read_backup(args.backup)))
        # JSON remains the actual preview regardless of local terminal encoding.
        sys.stdout.write(preview.encode(sys.stdout.encoding or "utf-8", errors="backslashreplace").decode(sys.stdout.encoding or "utf-8"))
        if args.confirm:
            _write_confirmed(args.backup, args.output, preview)
        elif args.output is not None:
            print("Pouze náhled; soubor zapíše až --confirm.", file=sys.stderr)
    except ImportError as exc:
        print(str(exc), file=sys.stderr)
        return 2
    except OSError:
        print("Zálohu nebo výstup se nepodařilo otevřít či uložit.", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
