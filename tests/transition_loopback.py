"""Exercise the actual SDK client and private I.2e bytes on loopback only."""
import hashlib
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import transition

LOCAL = "127.0.0.1"


def run():
    image = (ROOT / "build/I2e/IN12-I2e.trial").read_bytes()
    with tempfile.TemporaryDirectory() as work, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener:
        path = Path(work) / "fixture.bin"
        path.write_bytes(image)
        listener.bind((LOCAL, 0))
        listener.settimeout(8)
        client = subprocess.Popen([sys.executable, "-B", __file__, str(path), str(listener.getsockname()[1])],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            request, peer = listener.recvfrom(1024)
            assert peer[0] == LOCAL
            command, port, size, digest = request.decode("ascii").split()
            assert command == "0" and int(size) == len(image) and digest == hashlib.md5(image).hexdigest()
            listener.sendto(b"OK", peer)
            with socket.create_connection((LOCAL, int(port)), timeout=8) as connection:
                received = bytearray()
                while len(received) < len(image):
                    expected = min(1460, len(image) - len(received))
                    end = len(received) + expected
                    while len(received) < end:
                        chunk = connection.recv(end-len(received))
                        if not chunk:
                            raise RuntimeError("Client stopped early")
                        received.extend(chunk)
                    if len(received) < len(image):
                        connection.sendall(str(expected).encode("ascii"))
                assert received == image
                connection.sendall(b"OK")
            client.wait(timeout=10)
            if client.returncode:
                raise RuntimeError(f"SDK client exit {client.returncode}")
            print(f"OK I.2e SDK loopback: {len(received)} B, UDP invitation, TCP peer, full byte comparison")
        finally:
            if client.poll() is None:
                client.kill()
                client.wait()


if __name__ == "__main__":
    if len(sys.argv) == 3:
        raise SystemExit(transition.sdk_client(LOCAL, Path(sys.argv[1]), "", transition.sdk_path(), int(sys.argv[2])))
    run()
