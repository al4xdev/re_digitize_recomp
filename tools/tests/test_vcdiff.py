"""VCDIFF decoder tests on deltas built here with a tiny encoder (RFC 3284
default code table, no secondary compression)."""
import io
import unittest
import zlib

from redigitize import vcdiff
from redigitize.vcdiff import VcdiffError


def vint(n: int) -> bytes:
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.append(0x80 | (n & 0x7F))
        n >>= 7
    return bytes(reversed(out))


HEADER = b"\xd6\xc3\xc4\x00\x00"


def window(target: bytes, data=b"", inst=b"", addr=b"", src=None, adler=True,
           target_seg=None, adler_value=None) -> bytes:
    """One window.  src = (pos, len) -> VCD_SOURCE; target_seg likewise."""
    win = 0
    pre = b""
    if src is not None:
        win |= vcdiff.VCD_SOURCE
        pre = vint(src[1]) + vint(src[0])
    if target_seg is not None:
        win |= vcdiff.VCD_TARGET
        pre = vint(target_seg[1]) + vint(target_seg[0])
    ck = b""
    if adler:
        win |= vcdiff.VCD_ADLER32
        v = zlib.adler32(target) if adler_value is None else adler_value
        ck = v.to_bytes(4, "big")
    body = (vint(len(target)) + b"\x00" + vint(len(data)) + vint(len(inst))
            + vint(len(addr)) + ck + data + inst + addr)
    return bytes([win]) + pre + vint(len(body)) + body


def run(delta: bytes, source: bytes = b"") -> bytes:
    out = io.BytesIO()
    vcdiff.apply_stream(io.BytesIO(delta), io.BytesIO(source), out)
    return out.getvalue()


# default code table opcodes used below
ADD0, RUN0 = 1, 0
def add_small(n): return 1 + n            # ADD size n (1..17)
def copy_small(mode, n): return 19 + 16 * mode + (n - 3)   # COPY size 4..18


class CodeTable(unittest.TestCase):
    def test_known_entries(self):
        t = vcdiff.CODE_TABLE
        self.assertEqual(t[0][0], (vcdiff.RUN, 0, 0))
        self.assertEqual(t[1][0], (vcdiff.ADD, 0, 0))
        self.assertEqual(t[18][0], (vcdiff.ADD, 17, 0))
        self.assertEqual(t[19][0], (vcdiff.COPY, 0, 0))
        self.assertEqual(t[34][0], (vcdiff.COPY, 18, 0))
        self.assertEqual(t[162][0], (vcdiff.COPY, 18, 8))
        self.assertEqual(t[163], ((vcdiff.ADD, 1, 0), (vcdiff.COPY, 4, 0)))
        self.assertEqual(t[234], ((vcdiff.ADD, 4, 0), (vcdiff.COPY, 6, 5)))
        self.assertEqual(t[235], ((vcdiff.ADD, 1, 0), (vcdiff.COPY, 4, 6)))
        self.assertEqual(t[246], ((vcdiff.ADD, 4, 0), (vcdiff.COPY, 4, 8)))
        self.assertEqual(t[247], ((vcdiff.COPY, 4, 0), (vcdiff.ADD, 1, 0)))
        self.assertEqual(t[255], ((vcdiff.COPY, 4, 8), (vcdiff.ADD, 1, 0)))


class Decode(unittest.TestCase):
    def test_add_run(self):
        t = b"hello" + b"x" * 300
        inst = bytes([add_small(5), RUN0]) + vint(300)
        d = HEADER + window(t, data=b"hello" + b"x", inst=inst)
        self.assertEqual(run(d), t)

    def test_add_large_size_varint(self):
        t = bytes(range(200))
        d = HEADER + window(t, data=t, inst=bytes([ADD0]) + vint(200))
        self.assertEqual(run(d), t)

    def test_copy_self_from_source(self):
        src = b"0123456789abcdef"
        t = src[4:12] + src[0:4]
        inst = bytes([copy_small(0, 8), copy_small(0, 4)])
        d = HEADER + window(t, inst=inst, addr=vint(4) + vint(0), src=(0, 16))
        self.assertEqual(run(d, src), t)

    def test_source_segment_offset(self):
        src = b"junkjunk" + b"ABCDEFGH" + b"tail"
        d = HEADER + window(b"CDEF", inst=bytes([copy_small(0, 4)]),
                            addr=vint(2), src=(8, 8))
        self.assertEqual(run(d, src), b"CDEF")

    def test_overlapping_copy_from_target(self):
        # ADD "ab", then COPY 6 bytes from target offset 0 (no source: here=2)
        inst = bytes([add_small(2), copy_small(0, 6)])
        d = HEADER + window(b"abababab", data=b"ab", inst=inst, addr=vint(0))
        self.assertEqual(run(d), b"abababab")

    def test_here_mode(self):
        # source "wxyz"; target "wxyz" then COPY 4 with HERE: here=4+4=8,
        # addr = 8 - 8 = 0 -> source offset 0
        inst = bytes([copy_small(0, 4), copy_small(1, 4)])
        d = HEADER + window(b"wxyzwxyz", inst=inst, addr=vint(0) + vint(8),
                            src=(0, 4))
        self.assertEqual(run(d, b"wxyz"), b"wxyzwxyz")

    def test_near_and_same_modes(self):
        src = b"ABCDEFGH"
        # 1: SELF 0 (len4) -> cache near[0]=0, same[0]=0
        # 2: near slot 0 (mode 2) value 4 -> addr 0+4=4  (len 4)
        # 3: same slot 0 (mode 6) byte 0 -> same[0]=0 (len 4)
        t = b"ABCD" + b"EFGH" + b"ABCD"
        inst = bytes([copy_small(0, 4), copy_small(2, 4), copy_small(6, 4)])
        addr = vint(0) + vint(4) + b"\x00"
        d = HEADER + window(t, inst=inst, addr=addr, src=(0, 8))
        self.assertEqual(run(d, src), t)

    def test_paired_instructions(self):
        # opcode 163: ADD 1 + COPY 4 (mode 0); opcode 247: COPY 4 (mode 0) + ADD 1
        src = b"abcd"
        t = b"Z" + b"abcd" + b"abcd" + b"Y"
        inst = bytes([163, 247])
        d = HEADER + window(t, data=b"ZY", inst=inst,
                            addr=vint(0) + vint(0), src=(0, 4))
        self.assertEqual(run(d, src), t)

    def test_target_window_reads_output(self):
        w1 = window(b"12345678", data=b"12345678", inst=bytes([add_small(8)]))
        w2 = window(b"3456", inst=bytes([copy_small(0, 4)]), addr=vint(2),
                    target_seg=(0, 8))
        self.assertEqual(run(HEADER + w1 + w2), b"123456783456")

    def test_two_windows_and_app_header(self):
        head = b"\xd6\xc3\xc4\x00\x04" + vint(3) + b"app"
        w1 = window(b"AB", data=b"AB", inst=bytes([add_small(2)]))
        w2 = window(b"CD", data=b"CD", inst=bytes([add_small(2)]))
        self.assertEqual(run(head + w1 + w2), b"ABCD")

    def test_no_adler_flag(self):
        d = HEADER + window(b"AB", data=b"AB", inst=bytes([add_small(2)]),
                            adler=False)
        self.assertEqual(run(d), b"AB")

    def test_progress_called_per_window(self):
        w = window(b"A", data=b"A", inst=bytes([add_small(1)]))
        calls = []
        vcdiff.apply_stream(io.BytesIO(HEADER + w + w), None, io.BytesIO(),
                            lambda n, i: calls.append((n, i)))
        self.assertEqual(calls, [(1, 1), (2, 2)])


class Errors(unittest.TestCase):
    def test_bad_magic(self):
        with self.assertRaises(VcdiffError):
            run(b"nope!")

    def test_secondary_compressor_rejected(self):
        with self.assertRaises(VcdiffError):
            run(b"\xd6\xc3\xc4\x00\x01")

    def test_custom_code_table_rejected(self):
        with self.assertRaises(VcdiffError):
            run(b"\xd6\xc3\xc4\x00\x02")

    def test_adler_mismatch(self):
        d = HEADER + window(b"AB", data=b"AB", inst=bytes([add_small(2)]),
                            adler_value=1)
        with self.assertRaisesRegex(VcdiffError, "Adler"):
            run(d)

    def test_copy_address_out_of_range(self):
        d = HEADER + window(b"abcd", inst=bytes([copy_small(0, 4)]),
                            addr=vint(9), src=(0, 4))
        with self.assertRaises(VcdiffError):
            run(d, b"abcd")

    def test_truncated_source(self):
        d = HEADER + window(b"abcd", inst=bytes([copy_small(0, 4)]),
                            addr=vint(0), src=(0, 100))
        with self.assertRaises(VcdiffError):
            run(d, b"abcd")

    def test_length_mismatch(self):
        d = HEADER + window(b"ABC", data=b"AB", inst=bytes([add_small(2)]),
                            adler=False)
        with self.assertRaises(VcdiffError):
            run(d)

    def test_truncated_window(self):
        d = HEADER + window(b"AB", data=b"AB", inst=bytes([add_small(2)]))
        with self.assertRaises(VcdiffError):
            run(d[:-2])


if __name__ == "__main__":
    unittest.main()
