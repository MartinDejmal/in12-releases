"""Make an offline pair from a checked build and the original SV1.2 ZIP."""
import argparse
import hashlib
import sys
from pathlib import Path
import subprocess
import tempfile
import zipfile

from local_ota import inspect_image

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    output = ROOT / "build/I2c"
    subprocess.run([sys.executable, ROOT / "tools/check_build.py", "in12-lab"], check=True)
    lab, digest, kind = inspect_image(ROOT / ".pio/build/in12-lab/firmware.bin")
    if kind != "lab":
        raise ValueError("Chybí obraz in12-lab.")
    with zipfile.ZipFile(args.archive) as source:
        entries = [f for f in source.infolist() if f.filename.lower().endswith(".bin")]
        if len(entries) != 1 or entries[0].file_size != 495920:
            raise ValueError("Nejednoznačný nebo nesprávný archiv SV1.2.")
        old = source.read(entries[0])
    with tempfile.TemporaryDirectory() as work:
        new_file = Path(work) / "IN12-2.0-lab.bin"
        old_file = Path(work) / "IN12-SV1.2.bin"
        new_file.write_bytes(lab)
        old_file.write_bytes(old)
        _, legacy, kind = inspect_image(old_file)
        if kind != "sv12":
            raise ValueError("Neshoduje se otisk SV1.2.")
        subprocess.run([ROOT / "build/local_image-test.exe", "--lab", new_file,
                        "--legacy", old_file], check=True)
        output.mkdir(parents=True, exist_ok=True)
        sums = ""
        for file, expected in ((new_file, digest), (old_file, legacy)):
            dst = output / file.name
            dst.write_bytes(file.read_bytes())
            if hashlib.sha256(dst.read_bytes()).hexdigest() != expected:
                raise IOError(dst)
            sums += f"{expected}  {file.name}\n"
        (output / "SHA256SUMS.txt").write_bytes(sums.encode())
        (output / "README.txt").write_text(
            "Pouze pro test na náhradní sestavě HV1.0. Nejde o produkční vydání.\n"
            "Soukromá servisní sada. Nepublikovat. Po spárování stáhněte rescue.json.\n"
            "Postup v repozitáři najdete v docs/upgrade-sv12.md. Ověřte SHA256SUMS.txt.\n"
            "Návrat vyžaduje běžící aplikaci nebo její záchranný režim. Nenahrazuje zálohu nastavení.\n",
            encoding="utf-8-sig")
        print(sums, end="")


if __name__ == "__main__":
    main()
