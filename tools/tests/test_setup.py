"""setup/strings helpers on synthetic data (no game files)."""
import hashlib
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from redigitize import arcv, layout as L, setup as setup_mod, strings
from test_formats import make_btx
from test_iso import S, record, sector


def make_param_sfo(disc_id: str = "NPJH50588") -> bytes:
    raw_id = disc_id.encode("ascii") + b"\0"
    sfo = bytearray(64)
    sfo[0:4] = b"\0PSF"
    struct.pack_into("<IIII", sfo, 4, 0x0101, 36, 48, 1)
    struct.pack_into("<HHIII", sfo, 20, 0, 0x0204, len(raw_id), 16, 0)
    sfo[36:43] = b"DISC_ID"
    sfo[48:48 + len(raw_id)] = raw_id
    return bytes(sfo)


def make_tiny_arcv() -> tuple[bytes, bytes]:
    """Minimal valid ARCV0.BIN + ARCVINFO.BIN containing one BTX chunk."""
    btx_blob = make_btx(["Hello world"], [(1, 0)])
    arcv0 = btx_blob.ljust(0x800, b"\0")
    name = b"test/msg.btx\0"
    info_size = 0x20 + 24 + len(name)
    info = bytearray(info_size)
    info[0:4] = b"VCRA"
    struct.pack_into("<5I", info, 4, 0x101, 1, 0x800, info_size, 1)
    struct.pack_into("<6I", info, 0x20, len(btx_blob), 0, 0x20 + 24, 0, 0, 0)
    info[0x20 + 24:] = name
    return arcv0, bytes(info)


def tiny_psp_iso(path: Path, eboot: bytes, disc_id: str | None = None,
                 with_arcv: bool = False) -> None:
    """Synthetic PSP ISO with EBOOT.BIN, optional PARAM.SFO and optional ARCV."""
    dot = record(b"\0", 0, S, True)
    img = bytearray(30 * S)
    pvd = bytearray(S)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[156:190] = record(b"\0", 18, S, True)[:34]
    img[16 * S:17 * S] = pvd
    img[18 * S:19 * S] = sector(dot, record(b"PSP_GAME", 19, S, True))

    psp_game_recs = [dot, record(b"SYSDIR", 20, S, True)]
    if disc_id is not None:
        sfo = make_param_sfo(disc_id)
        psp_game_recs.append(record(b"PARAM.SFO;1", 22, len(sfo), False))
        img[22 * S:22 * S + len(sfo)] = sfo
    if with_arcv:
        arcv0, arcvinfo = make_tiny_arcv()
        psp_game_recs.append(record(b"USRDIR", 23, S, True))
        img[23 * S:24 * S] = sector(
            dot,
            record(b"ARCV0.BIN;1", 24, len(arcv0), False),
            record(b"ARCVINFO.BIN;1", 25, len(arcvinfo), False),
        )
        img[24 * S:24 * S + len(arcv0)] = arcv0
        img[25 * S:25 * S + len(arcvinfo)] = arcvinfo

    img[19 * S:20 * S] = sector(*psp_game_recs)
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
        with self.assertRaisesRegex(setup_mod.SetupError, "not a clean"):
            setup_mod.check_jp_iso(p)

    def test_wrong_disc_id_is_rejected(self):
        p = self.dir / "wrong.iso"
        tiny_psp_iso(p, b"~PSP" + b"\0" * 0x150, disc_id="ULJS00001")
        with self.assertRaisesRegex(setup_mod.SetupError, "unsupported disc id"):
            setup_mod.inspect_iso(p)

    def test_garbage_file(self):
        p = self.dir / "junk.iso"
        p.write_bytes(b"junk")
        with self.assertRaisesRegex(setup_mod.SetupError, "not a readable"):
            setup_mod.check_jp_iso(p)

    def test_clean_umd_and_psn_discs_recognized(self):
        p = self.dir / "psn.iso"
        tiny_psp_iso(p, b"~PSP" + b"\0" * 60, disc_id="NPJH50588")
        sha = L.sha256_file(p)
        fake_psn = L.CleanDisc("PSN", sha, L.JP_PSN_MD5, L.EN_PSN_ISO_SHA256)
        with mock.patch.dict(L.CLEAN_JP_DISCS, {sha: fake_psn}):
            disc = setup_mod.check_jp_iso(p)
            self.assertEqual(disc.label, "PSN")
            self.assertEqual(disc.md5, L.JP_PSN_MD5)

    def test_prepatched_operation_decoded_iso_runs_setup(self):
        en_elf = b"\x7fELF" + b"OD11" * 16
        en_elf_sha = hashlib.sha256(en_elf).hexdigest()
        p = self.dir / "prepatched_en.iso"
        tiny_psp_iso(p, en_elf, disc_id="NPJH50588", with_arcv=True)
        out_root = self.dir / "out"
        logs: list[str] = []
        with mock.patch.object(L, "EN_EBOOT_SHA256", en_elf_sha):
            info = setup_mod.inspect_iso(p)
            self.assertEqual(info.kind, "pre_patched_en")
            self.assertEqual(info.applied_patch, "sub")
            setup_mod.run_setup(p, "sub", out_root, log=logs.append)
        lay = L.Layout(out_root)
        self.assertTrue(lay.iso_en.is_file())
        self.assertEqual(lay.iso_en_variant.read_text().strip(), "sub")
        self.assertTrue((lay.usrdir_en / "ARCV0.BIN").is_file())
        self.assertTrue(lay.strings_en.is_file())
        self.assertTrue(any("pre-patched English disc detected" in m for m in logs))

    def test_modified_jp_iso_supports_unpatched_and_refuses_xdelta(self):
        eboot = bytearray(0x160)
        eboot[0:4] = b"~PSP"
        struct.pack_into("<I", eboot, 0xD0, L.DECRYPTION_TAG)
        p = self.dir / "trimmed_jp.iso"
        tiny_psp_iso(p, bytes(eboot), disc_id="NPJH50588", with_arcv=True)

        info = setup_mod.inspect_iso(p)
        self.assertEqual(info.kind, "modified_jp")

        with self.assertRaisesRegex(setup_mod.SetupError, "--patch none"):
            setup_mod.run_setup(p, "sub", self.dir / "fail_out", log=lambda _: None)

        out_root = self.dir / "ok_out"
        setup_mod.run_setup(p, "none", out_root, log=lambda _: None)
        lay = L.Layout(out_root)
        self.assertTrue(lay.strings_ja.is_file())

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
        raw = make_btx(["a", "b"], [(1, 0), (2, 0)])
        self.assertEqual([(p, c) for p, c, _ in strings.chunks(raw)], [("", raw)])
        self.assertEqual(list(strings.chunks(b"\0" * 64)), [])


if __name__ == "__main__":
    unittest.main()
