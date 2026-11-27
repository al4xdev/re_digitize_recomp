"""KCAP container reader (nested).

Layout (little endian), measured on the PSP data:

  0x00 char[4] "KCAP"
  0x04 u32     version (1)
  0x08 u32     size of the whole container (<= bytes available).  Can be stale
               (smaller than the furthest child end) on the English patch's
               camp/EndrollPack.pack; the reader then extends it to the table.
  0x0C u32     flags (0x10000 on plain packs, 0 on typed ones; meaning unknown)
  0x10 u32     entry count
  0x14 u32     type-name entry count (0 everywhere on PSP)
  0x18 u32     header size == offset of the entry table (0x20, or larger when a
               type-specific block such as HSMP/GMIP/XFEP sits at 0x20)
  0x1C u32     0
  [0x20 ...]   optional type block, starts with a 4-char tag (e.g. "HSMP")
  hdr_size     entry table: count * (u32 offset, u32 size), offsets relative to
               the KCAP start; (0, 0) = empty slot.  Children are 16-byte aligned
               in practice; sizes are exact.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, field

KCAP_MAGIC = b"KCAP"


class KcapError(ValueError):
    pass


@dataclass
class KcapNode:
    """One slot of a KCAP entry table."""
    index: int
    offset: int            # relative to the parent KCAP start
    size: int
    kind: str              # "void", "KCAP", "GMIO", "BTX", "TTPO", "raw"
    magic: bytes = b""
    kcap: "Kcap | None" = None


@dataclass
class Kcap:
    data: bytes            # exactly this container's bytes (data[:size])
    version: int
    size: int
    flags: int
    count: int
    header_size: int
    type_tag: bytes        # 4-char tag of the type block, or b""
    children: list[KcapNode] = field(default_factory=list)

    def child_bytes(self, node: KcapNode) -> bytes:
        return self.data[node.offset:node.offset + node.size]


def classify(chunk: bytes) -> str:
    """Identify a payload by magic; BTX may carry a meta offset in front."""
    m = chunk[:4]
    if m == b"KCAP":
        return "KCAP"
    if m == b"GMIO":
        return "GMIO"
    if m == b"TTPO":
        return "TTPO"
    if m == b"BTX " or chunk[4:8] == b"BTX ":
        return "BTX"
    return "raw"


def parse(data: bytes, *, recurse: bool = True) -> Kcap:
    if len(data) < 0x20 or data[:4] != KCAP_MAGIC:
        raise KcapError("not a KCAP")
    ver, size, flags, count, ntypes, hsize, pstart = struct.unpack_from(
        "<7I", data, 4)
    if ver != 1:
        raise KcapError(f"unsupported KCAP version {ver}")
    if size > len(data) or size < hsize or hsize + 8 * count > size:
        raise KcapError("inconsistent KCAP header")
    # The English fan patch grew a child of camp/EndrollPack.pack without
    # updating the header's size field; trust the table when it still fits in
    # the bytes we were given.
    for i in range(count):
        off, sz = struct.unpack_from("<II", data, hsize + 8 * i)
        if off + sz > size and off + sz <= len(data):
            size = off + sz
    data = data[:size]
    tag = data[0x20:0x24] if hsize > 0x20 else b""
    k = Kcap(data, ver, size, flags, count, hsize, tag)
    for i in range(count):
        off, sz = struct.unpack_from("<II", data, hsize + 8 * i)
        if off == 0 and sz == 0:
            k.children.append(KcapNode(i, 0, 0, "void"))
            continue
        if off < hsize or off + sz > size:
            raise KcapError(f"child {i} out of range")
        chunk = data[off:off + sz]
        node = KcapNode(i, off, sz, classify(chunk), chunk[:4])
        if node.kind == "KCAP" and recurse:
            try:
                node.kcap = parse(chunk)
            except KcapError:
                node.kind = "raw"  # coincidental magic
        k.children.append(node)
    return k


def walk(k: Kcap, path: tuple[int, ...] = ()):
    """Yield (path, node, parent_kcap) for every slot, depth first."""
    for n in k.children:
        p = path + (n.index,)
        yield p, n, k
        if n.kcap is not None:
            yield from walk(n.kcap, p)
