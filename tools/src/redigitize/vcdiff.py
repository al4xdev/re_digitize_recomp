"""VCDIFF (RFC 3284) decoder, as written by xdelta3.

Streams the delta window by window; each window's source segment is read from
the source file by offset, so a ~1 GB source is never held in memory (peak is
one source segment plus one target window; xdelta3 windows are small).

Facts measured on the Operation Decoded patch v1.1 (*.xdelta):
  header      d6 c3 c4 00  (the bytes "VCD" with the high bit set, version 0)
  Hdr_Indicator 0x04       only VCD_APPHEADER: no secondary compressor, no
                           custom code table (both are rejected here)
  Win_Indicator            VCD_SOURCE (0x01) and VCD_ADLER32 (0x04) are used;
                           VCD_TARGET (0x02) is supported but untested on real data
  Delta_Indicator          always 0 (sections are not compressed)

Window layout after the file header:
  u8 Win_Indicator
  [varint source_len, varint source_pos]    only if VCD_SOURCE or VCD_TARGET
  varint delta_len                          bytes that follow
  varint target_len, u8 Delta_Indicator,
  varint data_len, varint inst_len, varint addr_len,
  [u32 BE Adler-32 of the target window]    only if VCD_ADLER32
  data section, instruction section, address section

Varints are big-endian base 128 with the high bit as continuation.  COPY
addresses index "source segment followed by the target window written so far";
the address cache (4 near + 3*256 same slots) is reset for every window.
"""
from __future__ import annotations

import io
import zlib
from typing import BinaryIO, Callable

MAGIC = b"\xd6\xc3\xc4"
VCD_SOURCE, VCD_TARGET, VCD_ADLER32 = 0x01, 0x02, 0x04
VCD_DECOMPRESS, VCD_CODETABLE, VCD_APPHEADER = 0x01, 0x02, 0x04

NOOP, ADD, RUN, COPY = 0, 1, 2, 3
NEAR_SIZE, SAME_SIZE = 4, 3


class VcdiffError(ValueError):
    pass


def _build_code_table() -> list[tuple[tuple[int, int, int], tuple[int, int, int]]]:
    """The RFC 3284 section 5.6 default code table: 256 x (inst1, inst2),
    each inst = (type, size, mode); size 0 means "size follows as a varint"."""
    n = (NOOP, 0, 0)
    t = [((RUN, 0, 0), n)]                                   # 0
    t += [((ADD, s, 0), n) for s in range(0, 18)]            # 1..18
    for mode in range(9):                                    # 19..162
        t += [((COPY, 0, mode), n)]
        t += [((COPY, s, mode), n) for s in range(4, 19)]
    for mode in range(6):                                    # 163..234
        for add in range(1, 5):
            for cp in range(4, 7):
                t.append(((ADD, add, 0), (COPY, cp, mode)))
    for mode in range(6, 9):                                 # 235..246
        for add in range(1, 5):
            t.append(((ADD, add, 0), (COPY, 4, mode)))
    for mode in range(9):                                    # 247..255
        t.append(((COPY, 4, mode), (ADD, 1, 0)))
    assert len(t) == 256
    return t


CODE_TABLE = _build_code_table()


def read_varint(f: BinaryIO) -> int:
    v = 0
    for _ in range(10):
        b = f.read(1)
        if not b:
            raise VcdiffError("truncated varint")
        v = (v << 7) | (b[0] & 0x7F)
        if not b[0] & 0x80:
            return v
    raise VcdiffError("varint too long")


def _varint(buf: bytes, pos: int) -> tuple[int, int]:
    v = 0
    for i in range(10):
        if pos >= len(buf):
            raise VcdiffError("truncated varint in section")
        b = buf[pos]
        pos += 1
        v = (v << 7) | (b & 0x7F)
        if not b & 0x80:
            return v, pos
    raise VcdiffError("varint too long")


def _read_exact(f: BinaryIO, n: int, what: str) -> bytes:
    b = f.read(n)
    if len(b) != n:
        raise VcdiffError(f"truncated {what}")
    return b


def _decode_window(seg: bytes, target_len: int, data: bytes, inst: bytes,
                   addr: bytes) -> bytearray:
    """Run the instruction stream of one window; `seg` is the source segment."""
    target = bytearray()
    slen = len(seg)
    near = [0] * NEAR_SIZE
    same = [0] * (SAME_SIZE * 256)
    nxt = 0
    dpos = apos = ipos = 0
    while ipos < len(inst):
        pair = CODE_TABLE[inst[ipos]]
        ipos += 1
        for typ, size, mode in pair:
            if typ == NOOP:
                continue
            if size == 0:  # only ADD idx 1, RUN idx 0 and COPY size-0 slots
                size, ipos = _varint(inst, ipos)
            if typ == ADD:
                if dpos + size > len(data):
                    raise VcdiffError("ADD runs past data section")
                target += data[dpos:dpos + size]
                dpos += size
            elif typ == RUN:
                if dpos >= len(data):
                    raise VcdiffError("RUN runs past data section")
                target += data[dpos:dpos + 1] * size
                dpos += 1
            else:
                here = slen + len(target)
                if mode == 0:
                    a, apos = _varint(addr, apos)
                elif mode == 1:
                    v, apos = _varint(addr, apos)
                    a = here - v
                elif mode < 2 + NEAR_SIZE:
                    v, apos = _varint(addr, apos)
                    a = near[mode - 2] + v
                else:
                    if apos >= len(addr):
                        raise VcdiffError("address section exhausted")
                    a = same[(mode - 2 - NEAR_SIZE) * 256 + addr[apos]]
                    apos += 1
                if not 0 <= a < here:
                    raise VcdiffError(f"COPY address {a} outside 0..{here}")
                near[nxt] = a
                nxt = (nxt + 1) % NEAR_SIZE
                same[a % (SAME_SIZE * 256)] = a
                _copy(target, seg, a, size)
    if ipos != len(inst) or dpos != len(data) or apos != len(addr):
        raise VcdiffError("window sections not fully consumed")
    if len(target) != target_len:
        raise VcdiffError(
            f"window produced {len(target)} bytes, header says {target_len}")
    return target


def _copy(target: bytearray, seg: bytes, a: int, size: int) -> None:
    slen = len(seg)
    if a < slen:                      # part (or all) from the source segment
        take = min(size, slen - a)
        target += seg[a:a + take]
        a += take
        size -= take
    if size:                          # from the target written so far
        start = a - slen
        avail = len(target) - start
        if avail <= 0:
            raise VcdiffError("COPY from an empty target region")
        if size <= avail:
            target += target[start:start + size]
        else:                         # overlapping copy repeats with period `avail`
            pat = bytes(target[start:])
            target += (pat * (size // avail + 1))[:size]


def apply_stream(delta: BinaryIO, source: BinaryIO | None, out: BinaryIO,
                 progress: Callable[[int, int], None] | None = None) -> int:
    """Decode `delta` against `source` into `out` (must be readable and
    seekable when the delta uses VCD_TARGET).  Returns the bytes written.
    `progress(written, window_index)` is called after each window."""
    head = _read_exact(delta, 4, "header")
    if head[:3] != MAGIC or head[3] != 0:
        raise VcdiffError("not a VCDIFF file (magic d6 c3 c4 00 expected)")
    hind = _read_exact(delta, 1, "header")[0]
    if hind & VCD_DECOMPRESS:
        raise VcdiffError("secondary compression is not supported")
    if hind & VCD_CODETABLE:
        raise VcdiffError("custom code tables are not supported")
    if hind & VCD_APPHEADER:
        _read_exact(delta, read_varint(delta), "application header")
    written = 0
    index = 0
    while True:
        wb = delta.read(1)
        if not wb:
            break
        win = wb[0]
        if win & ~(VCD_SOURCE | VCD_TARGET | VCD_ADLER32):
            raise VcdiffError(f"unknown Win_Indicator 0x{win:02x}")
        seg = b""
        if win & (VCD_SOURCE | VCD_TARGET):
            if win & VCD_SOURCE and win & VCD_TARGET:
                raise VcdiffError("window is both SOURCE and TARGET")
            slen = read_varint(delta)
            spos = read_varint(delta)
            if win & VCD_SOURCE:
                if source is None:
                    raise VcdiffError("delta needs a source file")
                source.seek(spos)
                seg = _read_exact(source, slen, "source segment")
            else:
                if spos + slen > written:
                    raise VcdiffError("TARGET segment beyond written output")
                out.seek(spos)
                seg = _read_exact(out, slen, "target segment")
                out.seek(written)
        dlen = read_varint(delta)
        body = _read_exact(delta, dlen, "window")
        b = io.BytesIO(body)
        tlen = read_varint(b)
        if _read_exact(b, 1, "Delta_Indicator")[0] != 0:
            raise VcdiffError("compressed delta sections are not supported")
        n_data, n_inst, n_addr = (read_varint(b) for _ in range(3))
        want = None
        if win & VCD_ADLER32:
            want = int.from_bytes(_read_exact(b, 4, "checksum"), "big")
        data = _read_exact(b, n_data, "data section")
        inst = _read_exact(b, n_inst, "instruction section")
        addr = _read_exact(b, n_addr, "address section")
        if b.read(1):
            raise VcdiffError("trailing bytes in window")
        target = _decode_window(seg, tlen, data, inst, addr)
        if want is not None and zlib.adler32(target) != want:
            raise VcdiffError(f"window {index}: Adler-32 mismatch")
        out.seek(written)
        out.write(target)
        written += len(target)
        index += 1
        if progress:
            progress(written, index)
    return written


def apply(delta_path, source_path, out_path,
          progress: Callable[[int, int], None] | None = None) -> int:
    """File wrapper.  Writes to `out_path` + ".part" and renames on success so
    a failed run never leaves something that looks like a finished output."""
    from pathlib import Path
    out_path = Path(out_path)
    part = out_path.with_name(out_path.name + ".part")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(delta_path, "rb") as d, open(source_path, "rb") as s, \
            open(part, "w+b") as o:
        n = apply_stream(d, s, o, progress)
    part.replace(out_path)
    return n
