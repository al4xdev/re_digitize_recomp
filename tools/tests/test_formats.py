"""Cheap sanity tests. Synthetic round-trips always run; the game-data checks
are skipped when the disc files are not present."""
import os
import struct
import unittest
from pathlib import Path

from redigitize import arcv, btx, kcap

USRDIR = Path(os.environ.get(
    "REDIGITIZE_USRDIR",
    Path(__file__).resolve().parents[2] / "game/jp/disc/PSP_GAME/USRDIR"))


def make_btx(strings, tail=None):
    """Build a 'meta'-layout BTX chunk (tail = [(speaker, voice)])."""
    n = len(strings)
    table = 0x18
    pos = table + 8 * n
    body, ptrs = b"", []
    for s in strings:
        ptrs.append(pos + len(body) - 0)
        raw = s.encode("utf-16-le") + b"\0\0"
        raw += b"\0" * (-len(raw) % 4)
        body += raw
    ent = b"".join(struct.pack("<II", i, ptrs[i] - (table + 8 * i))
                   for i in range(n))
    tail_off = table + 8 * n + len(body)
    tl = b"".join(struct.pack("<III", i, *tail[i]) for i in range(n))
    return (struct.pack("<I4sIIII", tail_off, b"BTX ", 1, 12, 1, n)
            + ent + body + tl)


class SyntheticTests(unittest.TestCase):
    def test_btx(self):
        raw = make_btx(["こんにちは", "", "abc\n<n1>"], [(1001, 0), (7, 5), (0, 9)])
        lines = btx.parse(raw)
        self.assertEqual([l.text for l in lines], ["こんにちは", "", "abc\n<n1>"])
        self.assertEqual([(l.speaker, l.voice) for l in lines],
                         [(1001, 0), (7, 5), (0, 9)])

    def test_kcap_nested(self):
        inner_btx = make_btx(["x"], [(1, 2)])
        inner = (b"KCAP" + struct.pack("<7I", 1, 0x28 + len(inner_btx), 0x10000,
                                       1, 0, 0x20, 0)
                 + struct.pack("<II", 0x30, len(inner_btx)) + b"\0" * 8
                 + inner_btx)
        inner = inner[:8] + struct.pack("<I", len(inner)) + inner[12:]
        outer = (b"KCAP" + struct.pack("<7I", 1, 0x30 + len(inner), 0x10000,
                                       2, 0, 0x20, 0)
                 + struct.pack("<II", 0x30, len(inner)) + struct.pack("<II", 0, 0)
                 + inner)
        outer = outer[:8] + struct.pack("<I", len(outer)) + outer[12:]
        k = kcap.parse(outer)
        kinds = [(p, n.kind) for p, n, _ in kcap.walk(k)]
        self.assertEqual(kinds, [((0,), "KCAP"), ((0, 0), "BTX"), ((1,), "void")])

    def test_stale_size_field(self):
        # EN EndrollPack: header size field smaller than the last child's end,
        # but the bytes are present (the entry data is longer than the field).
        payload = b"\x01" * 0x40
        raw = (b"KCAP" + struct.pack("<7I", 1, 0x28, 0x10000, 1, 0, 0x20, 0)
               + struct.pack("<II", 0x28, len(payload)) + payload)
        k = kcap.parse(raw)
        self.assertEqual(k.size, 0x28 + len(payload))
        self.assertEqual(k.children[0].kind, "raw")
        with self.assertRaises(kcap.KcapError):
            kcap.parse(raw[:-1])

    def test_btx_strings_past_chunk(self):
        # EN EndrollPack layout: plain BTX whose string pointers leave the chunk.
        table = 0x18
        raw = (b"BTX " + struct.pack("<IIIII", 1, 0x10, 0, 1, 1)
               + struct.pack("<II", 7, 0x20 - table))
        extra = b"\0" * (0x20 - len(raw)) + "ok".encode("utf-16-le") + b"\0\0"
        with self.assertRaises(btx.BtxError):
            btx.parse(raw)
        self.assertEqual([(l.id, l.text) for l in btx.parse(raw, extra)],
                         [(7, "ok")])

    def test_bad_magic(self):
        with self.assertRaises(kcap.KcapError):
            kcap.parse(b"XXXX" + b"\0" * 64)


@unittest.skipUnless((USRDIR / "ARCV0.BIN").exists(), "game data not present")
class GameDataTests(unittest.TestCase):
    def test_archive(self):
        with arcv.Arcv(USRDIR / "ARCV0.BIN", USRDIR / "ARCVINFO.BIN") as a:
            self.assertEqual(a.info.count, 2903)
            self.assertEqual(a.info.validate(a.size), [])
            for e in a.info.entries[:50]:
                self.assertEqual(len(a.read(e)), e.size)
            kcaps = [e for e in a.info.entries if a.read(e)[:4] == b"KCAP"]
            self.assertEqual(len(kcaps), 1286)


if __name__ == "__main__":
    unittest.main()
