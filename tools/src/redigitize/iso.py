"""Minimal ISO 9660 reader for PSP UMD images (bsdtar cannot open them).

Layout facts measured on NPJH-50588 (sector size 2048):
  sector 16        Primary Volume Descriptor: type 1, "CD001" at [1:6]
  PVD[156:190]     root directory record (34 bytes)
  directory record u8 length, [2:6] extent LBA (LE), [10:14] size (LE),
                   [25] flags (bit 1 = directory), [32] name length, [33:] name
  names            file names carry a ";1" version suffix, which is stripped;
                   "." and ".." are the one-byte names 0x00 / 0x01
  directory data   records never straddle a sector; a zero length byte means
                   "skip to the next sector"
Only the plain ISO 9660 tree is read (no Joliet, no Rock Ridge): the PSP reads
that one.  Extents are single (no multi-extent files on the disc).
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from pathlib import Path, PurePosixPath
from typing import BinaryIO, Iterator

SECTOR = 2048
COPY_CHUNK = 1 << 22


class IsoError(ValueError):
    pass


@dataclass(frozen=True)
class IsoEntry:
    path: str          # POSIX path without a leading slash, ";1" stripped
    lba: int
    size: int
    is_dir: bool


class Iso:
    def __init__(self, path):
        self._f: BinaryIO = open(path, "rb")
        try:
            pvd = self._read(16 * SECTOR, SECTOR)
            if pvd[0] != 1 or pvd[1:6] != b"CD001":
                raise IsoError("not an ISO 9660 image (no PVD at sector 16)")
            root = pvd[156:190]
            self._root = (struct.unpack_from("<I", root, 2)[0],
                          struct.unpack_from("<I", root, 10)[0])
        except Exception:
            self._f.close()
            raise
        self._index: dict[str, IsoEntry] | None = None

    def close(self) -> None:
        self._f.close()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def _read(self, off: int, n: int) -> bytes:
        self._f.seek(off)
        b = self._f.read(n)
        if len(b) != n:
            raise IsoError("image truncated")
        return b

    def _dir(self, lba: int, size: int, prefix: str) -> Iterator[IsoEntry]:
        data = self._read(lba * SECTOR, size)
        i = 0
        while i < len(data):
            n = data[i]
            if n == 0:
                i = (i // SECTOR + 1) * SECTOR
                continue
            rec = data[i:i + n]
            i += n
            if len(rec) < 34 or len(rec) < 33 + rec[32]:
                raise IsoError("corrupt directory record")
            name = rec[33:33 + rec[32]]
            if name in (b"\0", b"\1"):
                continue
            name = name.decode("ascii").split(";")[0]
            if not name or "/" in name or name in (".", ".."):
                raise IsoError(f"unsafe name in directory record: {name!r}")
            entry = IsoEntry(prefix + name, struct.unpack_from("<I", rec, 2)[0],
                             struct.unpack_from("<I", rec, 10)[0],
                             bool(rec[25] & 2))
            yield entry
            if entry.is_dir:
                yield from self._dir(entry.lba, entry.size, entry.path + "/")

    def entries(self) -> list[IsoEntry]:
        """All files and directories, depth first, in directory order."""
        if self._index is None:
            lst = list(self._dir(*self._root, ""))
            self._index = {e.path: e for e in lst}
        return list(self._index.values())

    def find(self, path: str) -> IsoEntry:
        self.entries()
        key = str(PurePosixPath(path.strip("/")))
        try:
            return self._index[key]  # type: ignore[index]
        except KeyError:
            raise FileNotFoundError(path) from None

    def read_file(self, path: str) -> bytes:
        """Whole file in memory; meant for small files such as EBOOT.BIN."""
        e = self.find(path)
        if e.is_dir:
            raise IsADirectoryError(path)
        return self._read(e.lba * SECTOR, e.size)

    def copy_file(self, path: str, dest: BinaryIO) -> int:
        e = self.find(path)
        self._f.seek(e.lba * SECTOR)
        left = e.size
        while left:
            b = self._f.read(min(left, COPY_CHUNK))
            if not b:
                raise IsoError(f"{path}: image truncated")
            dest.write(b)
            left -= len(b)
        return e.size

    def extract(self, out_dir, only: str | None = None) -> tuple[int, int]:
        """Extract everything (or the one file `only`) below out_dir.
        Returns (files, bytes)."""
        out = Path(out_dir)
        files = total = 0
        for e in self.entries():
            if only is not None and e.path != only.strip("/"):
                continue
            dest = out / e.path
            if e.is_dir:
                dest.mkdir(parents=True, exist_ok=True)
                continue
            dest.parent.mkdir(parents=True, exist_ok=True)
            with open(dest, "wb") as f:
                total += self.copy_file(e.path, f)
            files += 1
        if only is not None and not files:
            raise FileNotFoundError(only)
        return files, total
