"""BTX text table reader (UTF-16LE strings).

Two layouts exist on the PSP, both with the same core:

  Plain ("flag1"), 33 chunks, all in Keep/LanguageKeep_jp.res:
    0x00 "BTX "  0x04 u32 version=1  0x08 u32 header_size=0x10  0x0C u32 0
    0x10 u32 1   0x14 u32 count
  With tail ("meta"), everything else (map/text/*.pack, battle tutorials ...):
    0x00 u32 tail_off   0x04 "BTX "  0x08 u32 version=1  0x0C u32 header_size=12
    0x10 u32 1          0x14 u32 count
  Common:
    (string pointers may point past the chunk end, see parse(extra=...))
    0x18 entry[count]: u32 text_id, u32 ptr  (string at record_start + ptr)
    strings: UTF-16LE, NUL terminated; "meta" strings are 4-byte aligned
    tail (meta only) at tail_off, runs to the end of the chunk: <III records
         text_id, speaker_id, voice_line (raw dword).  Usually one per entry in
         entry order with text_id == entry id (3608 of 3628 chunks); in the
         others the ids/order differ, and one chunk has 5 fewer records.
         We pair by position and expose the tail's own id as `tail_id`.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass

BTX_MAGIC = b"BTX "


class BtxError(ValueError):
    pass


@dataclass(frozen=True)
class BtxLine:
    id: int
    text: str
    speaker: int | None   # None when the chunk has no tail (or it is too short)
    voice: int | None
    tail_id: int | None = None  # tail record's own id; differs from `id` in a
                                # few chunks (tail order/ids are not always
                                # the entry order), see README


def parse(data: bytes, extra: bytes = b"") -> list[BtxLine]:
    """Parse one chunk.  `extra` is whatever follows the chunk in memory: the
    English patch's camp/EndrollPack.pack BTX keeps its strings far past the
    chunk end (pointers relative to the chunk start still resolve there once
    the whole archive entry is loaded).  Only string reads may reach into it.
    """
    chunk_len = len(data)
    if chunk_len < 0x18:
        raise BtxError("too short")
    if data[:4] == BTX_MAGIC:
        base, tail_off = 0, None
    elif data[4:8] == BTX_MAGIC:
        base, tail_off = 4, struct.unpack_from("<I", data, 0)[0]
    else:
        raise BtxError("no BTX magic")
    ver, hsize = struct.unpack_from("<2I", data, base + 4)
    one, count = struct.unpack_from("<2I", data, 0x10)
    if ver != 1 or one != 1:
        raise BtxError(f"unexpected header {ver} {hsize} {one}")
    table = 0x18
    if table + 8 * count > chunk_len:
        raise BtxError("entry table past end")
    tails: list[tuple[int, int, int]] = []
    if tail_off is not None:
        if tail_off > chunk_len:
            raise BtxError("tail past end")
        tails = [struct.unpack_from("<III", data, tail_off + 12 * i)
                 for i in range((chunk_len - tail_off) // 12)]
    lines: list[BtxLine] = []
    data = data + extra
    for i in range(count):
        rec = table + 8 * i
        tid, ptr = struct.unpack_from("<II", data, rec)
        start = rec + ptr
        end = start
        while end + 2 <= len(data) and data[end:end + 2] != b"\0\0":
            end += 2
        if end + 2 > len(data) or start >= len(data):
            raise BtxError(f"entry {i}: unterminated string")
        text = data[start:end].decode("utf-16-le", errors="surrogatepass")
        if i < len(tails):
            ttid, spk, voice = tails[i]
            lines.append(BtxLine(tid, text, spk, voice, ttid))
        else:
            lines.append(BtxLine(tid, text, None, None))
    return lines
