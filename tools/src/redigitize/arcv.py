"""ARCVINFO.BIN / ARCV0.BIN reader.

ARCVINFO.BIN layout (little endian), all measured on NPJH-50588:

  0x00  char[4]  magic "VCRA"
  0x04  u32      version (0x101)
  0x08  u32      entry count (2903)
  0x0C  u32      offset unit (0x800); ARCV0 offsets are stored in these units
  0x10  u32      ARCVINFO.BIN file size
  0x14  u32      1 (unknown)
  0x18  u64      0 (unknown)
  0x20  entry[count], 24 bytes each:
          +0x00 u32 size         payload size in bytes (uncompressed, see README)
          +0x04 u32 0            always 0 (unknown)
          +0x08 u32 name_off     offset of a NUL-terminated ASCII path in ARCVINFO
          +0x0C u32 offset_units payload offset in ARCV0 = offset_units * 0x800
          +0x10 u32 header_off   offset of a 32-byte "MARV" record (0 = none)
          +0x14 u32 extra_off    offset of a 24-byte record (0 = none), unknown use
  then   MARV record pool (32 bytes each), a pool of 24-byte "extra" records,
  then   the name string pool (up to end of file).
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from pathlib import PurePosixPath

ARCVINFO_MAGIC = b"VCRA"
ENTRY_TABLE_OFF = 0x20
ENTRY_SIZE = 24
MARV_SIZE = 32
EXTRA_SIZE = 24


@dataclass(frozen=True)
class MarvRecord:
    """32-byte per-entry descriptor referenced by header_off.

    Field meaning is only partly understood (see README); raw values are kept.
    """
    version: int      # always 1
    head_size: int    # [2] e.g. KCAP size without the trailing texture block
    f3: int           # [3] 4 / 16 / 128 (unknown)
    f4: int           # [4] size of the trailing VRAM/texture block + 32 (guess)
    f5: int           # [5]
    f6: int           # [6]
    f7: int           # [7] head_size rounded up + 32 (guess)

    @classmethod
    def parse(cls, data: bytes, off: int) -> "MarvRecord":
        magic, *rest = struct.unpack_from("<4s7I", data, off)
        if magic != b"MARV":
            raise ValueError(f"bad MARV record magic at 0x{off:x}: {magic!r}")
        return cls(*rest)


@dataclass(frozen=True)
class ArcvEntry:
    index: int
    name: str
    size: int
    offset: int          # absolute byte offset in ARCV0.BIN
    header_off: int
    extra_off: int
    marv: MarvRecord | None
    extra: bytes | None  # raw 24-byte record, unknown semantics


class ArcvInfo:
    def __init__(self, info: bytes):
        if len(info) < ENTRY_TABLE_OFF or info[:4] != ARCVINFO_MAGIC:
            raise ValueError("not an ARCVINFO.BIN (magic VCRA expected)")
        (self.version, self.count, self.unit, self.declared_size,
         self.unk14) = struct.unpack_from("<5I", info, 4)
        if self.declared_size != len(info):
            raise ValueError("ARCVINFO size field does not match file size")
        table_end = ENTRY_TABLE_OFF + self.count * ENTRY_SIZE
        if table_end > len(info):
            raise ValueError("entry table runs past end of file")
        self.entries: list[ArcvEntry] = []
        for i in range(self.count):
            size, z, name_off, units, hdr, extra = struct.unpack_from(
                "<6I", info, ENTRY_TABLE_OFF + i * ENTRY_SIZE)
            if z != 0:
                raise ValueError(f"entry {i}: reserved field is {z}")
            end = info.index(b"\0", name_off)
            name = info[name_off:end].decode("ascii")
            marv = MarvRecord.parse(info, hdr) if hdr else None
            ex = info[extra:extra + EXTRA_SIZE] if extra else None
            self.entries.append(ArcvEntry(i, name, size, units * self.unit,
                                          hdr, extra, marv, ex))

    def validate(self, arcv0_size: int) -> list[str]:
        """Return a list of problems (empty = entries tile/fit inside ARCV0)."""
        problems: list[str] = []
        ordered = sorted(self.entries, key=lambda e: e.offset)
        prev_end = 0
        for e in ordered:
            if e.offset % self.unit:
                problems.append(f"{e.name}: offset not unit aligned")
            if e.offset + e.size > arcv0_size:
                problems.append(f"{e.name}: runs past end of ARCV0")
            if e.offset < prev_end:
                problems.append(f"{e.name}: overlaps previous entry")
            prev_end = max(prev_end, e.offset + e.size)
        return problems


def safe_relpath(name: str) -> PurePosixPath:
    """Archive names are relative POSIX paths; refuse anything that escapes."""
    p = PurePosixPath(name)
    if p.is_absolute() or ".." in p.parts or not p.parts:
        raise ValueError(f"unsafe archive path: {name!r}")
    return p


class Arcv:
    """ARCV0.BIN + ARCVINFO.BIN pair."""

    def __init__(self, arcv0_path, arcvinfo_path):
        with open(arcvinfo_path, "rb") as f:
            self.info = ArcvInfo(f.read())
        self._path = arcv0_path
        self._f = open(arcv0_path, "rb")
        self._f.seek(0, 2)
        self.size = self._f.tell()

    def close(self):
        self._f.close()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def read(self, entry: ArcvEntry) -> bytes:
        self._f.seek(entry.offset)
        data = self._f.read(entry.size)
        if len(data) != entry.size:
            raise EOFError(entry.name)
        return data
