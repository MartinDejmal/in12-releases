# Generate from local assets only. No filesystem partition or network required.
Import("env")
from pathlib import Path
import gzip
import sys

root = Path(env["PROJECT_DIR"])
target = root / ".pio" / "generated"
target.mkdir(parents=True, exist_ok=True)
env.Append(CPPPATH=[str(target)])

header = target / "web_asset.h"
content = "#pragma once\n"
for name in ("index", "settings", "about", "rescue"):
    data = gzip.compress((root / "web" / (name + ".html")).read_bytes(), compresslevel=9, mtime=0)
    content += f"static const uint8_t {name}Gz[] PROGMEM = {{\n" + ",".join(map(str, data)) + "\n};\n"
if not header.exists() or header.read_text() != content:
    header.write_text(content)
