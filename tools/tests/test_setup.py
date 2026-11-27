"""setup/strings helpers on synthetic data (no game files)."""
import struct
import tempfile
import unittest
from pathlib import Path

from redigitize import setup as setup_mod
from redigitize import strings
from test_iso import S, record, sector


def tiny_psp_iso(path: Path, eboot: bytes) -> None:
    """PSP_GAME/SYSDIR/EBOOT.BIN only."""
    dot = record(b"\0", 0, S, True)
    img = bytearray(24 * S)
    pvd = bytearray(S)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[156:190] = record(b"\0", 18, S, True)[:34]
    img[16 * S:17 * S] = pvd
    img[18 * S:19 * S] = sector(dot, record(b"PSP_GAME", 19, S, True))
    img[19 * S:20 * S] = sector(dot, record(b"SYSDIR", 20, S, True))
    img[20 * S:21 * S] = sector(dot, record(b"EBOOT.BIN;1", 21, len(eboot), False))
    img[21 * S:21 * S + len(eboot)] = eboot
    path.write_bytes(img)


class CheckIso(unittest.TestCase):
    def setUp(self):
        self._t = tempfile.TemporaryDirectory()
        self.dir = Path(self._t.name)

    def tearDown(self):
        self._t.cleanup()

    def test_missing(self):
        with self.assertRaisesRegex(setup_mod.SetupError, "not found"):
            setup_mod.check_jp_iso(self.dir / "nope.iso")

    def test_patched_elf_is_diagnosed(self):
        p = self.dir / "en.iso"
        tiny_psp_iso(p, b"\x7fELF" + b"\0" * 60)
        with self.assertRaisesRegex(setup_mod.SetupError,
                                    "already modified/patched"):
            setup_mod.check_jp_iso(p)

    def test_other_iso_is_not_the_clean_disc(self):
        p = self.dir / "other.iso"
        tiny_psp_iso(p, b"~PSP" + b"\0" * 60)
        with self.assertRaisesRegex(setup_mod.SetupError, "not the clean"):
            setup_mod.check_jp_iso(p)

    def test_garbage_file(self):
        p = self.dir / "junk.iso"
        p.write_bytes(b"junk")
        with self.assertRaisesRegex(setup_mod.SetupError, "not a readable"):
            setup_mod.check_jp_iso(p)

    def test_disc_complete(self):
        p = self.dir / "t.iso"
        tiny_psp_iso(p, b"~PSP" + b"\0" * 60)
        out = self.dir / "disc"
        self.assertFalse(setup_mod.disc_complete(p, out))
        from redigitize import iso
        with iso.Iso(p) as i:
            i.extract(out)
        self.assertTrue(setup_mod.disc_complete(p, out))
        (out / "PSP_GAME/SYSDIR/EBOOT.BIN").write_bytes(b"short")
        self.assertFalse(setup_mod.disc_complete(p, out))


class Strings(unittest.TestCase):
    def test_id_and_roundtrip(self):
        self.assertEqual(strings.make_id("map/a.pack", "3.0", 7), "map/a.pack#3.0#7")
        self.assertEqual(strings.make_id("x.bin", "", 1), "x.bin##1")
        data = {"a#1#1": {"text": "こんにちは\n<n1>", "speaker": 5, "voice": None},
                "a#1#2": {"text": "", "speaker": None, "voice": None}}
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "s" / "x.json"
            strings.write(data, p)
            self.assertEqual(strings.load(p), data)

    def test_chunks_plain_btx_and_repeated_ids(self):
        from test_formats import make_btx
        raw = make_btx(["a", "b"], [(1, 0), (2, 0)])
        self.assertEqual([(p, c) for p, c, _ in strings.chunks(raw)], [("", raw)])
        self.assertEqual(list(strings.chunks(b"\0" * 64)), [])


if __name__ == "__main__":
    unittest.main()
