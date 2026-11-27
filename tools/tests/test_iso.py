"""ISO 9660 reader tests on a tiny image built here (no game files)."""
import struct
import tempfile
import unittest
from pathlib import Path

from redigitize import iso

S = iso.SECTOR


def record(name: bytes, lba: int, size: int, is_dir: bool) -> bytes:
    n = 33 + len(name)
    n += n % 2                      # records are padded to an even length
    rec = bytearray(n)
    rec[0] = n
    struct.pack_into("<I", rec, 2, lba)
    struct.pack_into(">I", rec, 6, lba)
    struct.pack_into("<I", rec, 10, size)
    struct.pack_into(">I", rec, 14, size)
    rec[25] = 2 if is_dir else 0
    rec[32] = len(name)
    rec[33:33 + len(name)] = name
    return bytes(rec)


def sector(*records: bytes) -> bytes:
    return b"".join(records).ljust(S, b"\0")


def build(path: Path) -> bytes:
    """root: DIR/, A.TXT;1 ; DIR: B.BIN;1 (spans sectors).  Returns B's data."""
    b_data = bytes(range(256)) * 20            # 5120 bytes, 3 sectors
    dot = record(b"\0", 0, S, True)
    dotdot = record(b"\1", 0, S, True)
    root_dir = sector(dot, dotdot, record(b"DIR", 19, S, True),
                      record(b"A.TXT;1", 20, 5, False))
    sub = sector(dot, dotdot, record(b"B.BIN;1", 21, len(b_data), False))
    pvd = bytearray(S)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[156:190] = record(b"\0", 18, S, True)[:34]
    img = bytearray(24 * S)
    img[16 * S:17 * S] = pvd
    img[18 * S:19 * S] = root_dir
    img[19 * S:20 * S] = sub
    img[20 * S:20 * S + 5] = b"hello"
    img[21 * S:21 * S + len(b_data)] = b_data
    path.write_bytes(img)
    return b_data


class IsoTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.img = self.dir / "t.iso"
        self.b = build(self.img)

    def tearDown(self):
        self._tmp.cleanup()

    def test_list(self):
        with iso.Iso(self.img) as i:
            got = [(e.path, e.size, e.is_dir) for e in i.entries()]
        self.assertEqual(got, [("DIR", S, True), ("DIR/B.BIN", len(self.b), False),
                               ("A.TXT", 5, False)])

    def test_read_file(self):
        with iso.Iso(self.img) as i:
            self.assertEqual(i.read_file("A.TXT"), b"hello")
            self.assertEqual(i.read_file("/DIR/B.BIN"), self.b)
            with self.assertRaises(FileNotFoundError):
                i.read_file("NOPE")
            with self.assertRaises(IsADirectoryError):
                i.read_file("DIR")

    def test_extract_all_and_one(self):
        with iso.Iso(self.img) as i:
            self.assertEqual(i.extract(self.dir / "all"), (2, 5 + len(self.b)))
            self.assertEqual(i.extract(self.dir / "one", only="A.TXT"), (1, 5))
            with self.assertRaises(FileNotFoundError):
                i.extract(self.dir / "x", only="ZZ")
        self.assertEqual((self.dir / "all/DIR/B.BIN").read_bytes(), self.b)
        self.assertEqual((self.dir / "one/A.TXT").read_bytes(), b"hello")
        self.assertFalse((self.dir / "one/DIR").exists())

    def test_not_an_iso(self):
        bad = self.dir / "bad.iso"
        bad.write_bytes(b"\0" * (20 * S))
        with self.assertRaises(iso.IsoError):
            iso.Iso(bad)
        short = self.dir / "short.iso"
        short.write_bytes(b"\0" * 100)
        with self.assertRaises(iso.IsoError):
            iso.Iso(short)

    def test_zero_length_byte_skips_to_next_sector(self):
        # root directory spanning two sectors: sector 18 holds only "." and
        # zero padding, the real records resume on sector 19 (which here is
        # also DIR's listing, so B.BIN shows up at the root)
        img = bytearray(self.img.read_bytes())
        img[18 * S:19 * S] = sector(record(b"\0", 18, S, True))
        struct.pack_into("<I", img, 16 * S + 156 + 10, 2 * S)
        self.img.write_bytes(img)
        with iso.Iso(self.img) as i:
            names = [e.path for e in i.entries()]
        self.assertEqual(names, ["B.BIN"])


if __name__ == "__main__":
    unittest.main()
