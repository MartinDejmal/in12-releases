import hashlib
import tempfile
import unittest
from pathlib import Path

from tools.check_uart_dump import SIZE, compare


class DumpTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.paths = [Path(tmp.name)/name for name in "ABC"]
        data = bytes.fromhex("e9020240") + bytes(SIZE-4)
        self.digest = hashlib.sha256(data).hexdigest()
        for path in self.paths:
            path.write_bytes(data)

    def test_reads_and_restore(self):
        self.assertEqual(compare(self.paths[:2]), self.digest)
        self.assertEqual(compare(self.paths, self.digest.upper()), self.digest)

    def test_repeated_or_unpinned(self):
        self.assertRaises(ValueError, compare, self.paths[:1]*2)
        self.assertRaises(ValueError, compare, self.paths)
        self.assertRaises(ValueError, compare, self.paths, "0"*64)

    def test_short_or_erased(self):
        for data in (b"", bytes([255])*SIZE):
            self.paths[1].write_bytes(data)
            self.assertRaises(ValueError, compare, self.paths[:2])

    def test_last_byte(self):
        with self.paths[2].open("r+b") as stream:
            stream.seek(SIZE-1)
            stream.write(b"x")
        with self.assertRaisesRegex(ValueError, "0x3fffff"):
            compare(self.paths, self.digest)
