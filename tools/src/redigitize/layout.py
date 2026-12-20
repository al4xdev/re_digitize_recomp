"""Where things live, and the hashes that identify the known disc images.

Repository root = three levels above this file (tools/src/redigitize); if the
package is installed elsewhere, the current directory is used instead.
All generated data goes under one gitignored root, `.local/` by default:

  <root>/disc/jp/            extracted Japanese disc (PSP_GAME/, UMD_DATA.BIN)
  <root>/disc/en/            extracted patched disc
  <root>/iso/redigitize_en.iso   patched ISO (+ redigitize_en.patch: variant name)
  <root>/strings/ja.json, en.json   see strings.py
"""
from __future__ import annotations

import hashlib
from dataclasses import dataclass
from pathlib import Path

_guess = Path(__file__).resolve().parents[3]
REPO_ROOT = _guess if (_guess / "tools" / "pyproject.toml").is_file() else Path.cwd()

DEFAULT_ROOT = REPO_ROOT / ".local"
PATCH_DIR = REPO_ROOT / "third_party" / "operation-decoded" / "data"
BUILD_BIN = REPO_ROOT / "out" / "bin" / "ReDigitizeNative"

@dataclass(frozen=True)
class CleanDisc:
    label: str
    sha256: str
    md5: str
    en_iso_sha256: dict[str, str]


DISC_ID = "NPJH50588"
DECRYPTION_TAG = 0xD91613F0

# Clean Japanese UMD disc, NPJH-50588.
JP_SHA256 = "2e103d07039f961079a78fe5abd9af3135587b78e3e98fb526a425818be8afc9"
JP_MD5 = "031400B3FEBB5C3B7CC5C83776C119F7"   # names the UMD xdelta files

# Clean Japanese PSN disc, NPJH-50588.
JP_PSN_SHA256 = "9bdc77a0f999be9cfcf8039d8b9e5492380002efa544c14946d693c4bdd9a1b2"
JP_PSN_MD5 = "512BA70738889081F262CBAFE5E49143"  # names the PSN xdelta files

# Patched ISOs (Operation Decoded v1.1).  "sub" matches the independent
# reference image (a CHD of the patched release converted back to ISO), byte
# for byte.  "dub" and the PSN outputs are the hashes this decoder produces,
# with every window passing the delta's own Adler-32 check.
EN_ISO_SHA256 = {
    "sub": "b5eb7bdbb668def7b37101ceef014ae761b2c5277941ec5267ef8f973e743c9a",
    "dub": "423fa452c9b425713977aec07b80d96be27c16052a452861e93e58caefca073f",
}
EN_PSN_ISO_SHA256 = {
    "sub": "d6ed6e557690a34c25d2956cae6eb1bbea66b0c964ef0bfe78e70fc8e89c46cf",
    "dub": "a6fefd53137313770a1fd9db4eb467298d7d5ced581de62b295dd687f54b1db3",
}

CLEAN_JP_DISCS: dict[str, CleanDisc] = {
    JP_SHA256: CleanDisc("UMD", JP_SHA256, JP_MD5, EN_ISO_SHA256),
    JP_PSN_SHA256: CleanDisc("PSN", JP_PSN_SHA256, JP_PSN_MD5, EN_PSN_ISO_SHA256),
}

ALL_EN_ISO_SHA256: dict[str, str] = {
    EN_ISO_SHA256["sub"]: "sub",
    EN_ISO_SHA256["dub"]: "dub",
    EN_PSN_ISO_SHA256["sub"]: "sub",
    EN_PSN_ISO_SHA256["dub"]: "dub",
}

EN_EBOOT_SHA256 = "281076c9e88876c72874e80e34f19bb0fef54abf8b4573c650768814f52816e9"
EN_ARCVINFO_SHA256 = "00941df7850478c530e628e7cce58ee473298ab355653e652a5951705bd751c6"
EN_ARCVINFO_DUB_SHA256 = "f5acd0dea9424e8efc704e1235153a764b9700d8185d3e91ecd6b2cc0fa8ae24"
EN_ARCVINFO_BY_HASH: dict[str, str] = {
    EN_ARCVINFO_SHA256: "sub",
    EN_ARCVINFO_DUB_SHA256: "dub",
}

PATCH_CHOICES = ("sub", "dub", "none")
USRDIR = Path("PSP_GAME") / "USRDIR"


def sha256_file(path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 22), b""):
            h.update(b)
    return h.hexdigest()


def patch_file(variant: str, md5: str = JP_MD5) -> Path:
    return PATCH_DIR / f"{md5}_{variant}.xdelta"


@dataclass(frozen=True)
class Layout:
    root: Path

    @property
    def disc_jp(self) -> Path: return self.root / "disc" / "jp"
    @property
    def disc_en(self) -> Path: return self.root / "disc" / "en"
    @property
    def iso_en(self) -> Path: return self.root / "iso" / "redigitize_en.iso"
    @property
    def iso_en_variant(self) -> Path: return self.root / "iso" / "redigitize_en.patch"
    @property
    def strings_ja(self) -> Path: return self.root / "strings" / "ja.json"
    @property
    def strings_en(self) -> Path: return self.root / "strings" / "en.json"
    @property
    def usrdir_jp(self) -> Path: return self.disc_jp / USRDIR
    @property
    def usrdir_en(self) -> Path: return self.disc_en / USRDIR
