"""Use the unmodified installed espota.py against the C++ mock sink on localhost."""
import importlib.util
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FICTITIOUS_PASSWORD = "00112233445566778899aabb"
ESPOTA = Path.home() / ".platformio" / "packages" / "framework-arduinoespressif8266" / "tools" / "espota.py"
EXECUTABLE = ROOT / "build" / "arduino-channel-loopback.exe"


def client(path):
    spec = importlib.util.spec_from_file_location("stock_espota", ESPOTA)
    module = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True
    spec.loader.exec_module(module)
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    return module.serve("127.0.0.1", "127.0.0.1", 8266, port, FICTITIOUS_PASSWORD, path, module.FLASH)


def run():
    size = 4687  # Multiple packets, final incomplete packet.
    with tempfile.TemporaryDirectory() as directory:
        payload = Path(directory) / "fixture.bin"
        payload.write_bytes(bytes((i * 17 + 3) & 255 for i in range(size)))
        server = subprocess.Popen([str(EXECUTABLE), str(size)], stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, text=True, encoding="ascii")
        try:
            # Ready marker is emitted immediately after successful bind.
            if server.stdout.readline().strip() != "LISTENING":
                raise RuntimeError("Loopback mock did not open; no OTA client launched")
            result = subprocess.run([sys.executable, "-X", "utf8", str(Path(__file__)), "--client", str(payload)],
                                    capture_output=True, text=True, timeout=15)
            output, error = server.communicate(timeout=10)
            if result.returncode or server.returncode or "MOCK_COMMITTED" not in output:
                raise RuntimeError(f"espota={result.returncode} mock={server.returncode}\n{result.stderr}\n{output}\n{error}")
            print("OK original espota.py: UDP auth, 4687 B TCP, independent MD5 and mock commit")
        finally:
            if server.poll() is None:
                server.terminate()
                server.wait(timeout=5)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--client":
        raise SystemExit(client(sys.argv[2]))
    run()
