"""String export: every BTX text of an ARCV0 archive as one flat JSON object.

Key (stable across languages as long as the archive layout is the same):
    "<archive entry path>#<chunk path>#<text id>"
  - archive entry path: the name stored in ARCVINFO.BIN, e.g. "map/text/x.pack"
  - chunk path: dotted KCAP child indices leading to the BTX chunk ("" when the
    entry itself is a BTX), e.g. "3.0"
  - text id: the BTX entry's own id, decimal
Value: {"text": str, "speaker": int|null, "voice": int|null}; speaker/voice
come from the BTX tail (null when the chunk has none), see btx.py.

A text id can repeat inside one chunk (5 times in map/text/sea01_text.pack
chunk 6, identically in JP and EN): the n-th repeat (n >= 1) gets the suffix
".n" on the id ("...#6#100", "...#6#100.1"), so nothing is lost.
"""
from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path

from . import arcv as arcv_mod
from . import btx, kcap


def chunks(entry_data: bytes):
    """Yield (path, bytes, trailing bytes) for every BTX chunk inside one archive entry."""
    if entry_data[:4] == b"KCAP":
        k = kcap.parse(entry_data)
        base = {(): 0}  # path -> absolute offset inside entry_data
        for p, n, par in kcap.walk(k):
            base[p] = base[p[:-1]] + n.offset
            if n.kind == "BTX":
                chunk = par.child_bytes(n)
                # bytes after the chunk, for strings stored past its end (EN)
                yield (".".join(map(str, p)), chunk,
                       entry_data[base[p] + len(chunk):])
    elif kcap.classify(entry_data) == "BTX":
        yield "", entry_data, b""


def make_id(entry: str, chunk: str, text_id) -> str:
    return f"{entry}#{chunk}#{text_id}"


@dataclass
class Export:
    strings: dict[str, dict] = field(default_factory=dict)
    repeats: int = 0   # ids that needed a ".n" suffix


def export(usrdir) -> Export:
    root = Path(usrdir)
    res = Export()
    with arcv_mod.Arcv(root / "ARCV0.BIN", root / "ARCVINFO.BIN") as a:
        for e in a.info.entries:
            for path, chunk, extra in chunks(a.read(e)):
                for ln in btx.parse(chunk, extra):
                    key = make_id(e.name, path, ln.id)
                    n = 0
                    while key in res.strings:
                        n += 1
                        key = make_id(e.name, path, f"{ln.id}.{n}")
                    res.repeats += n > 0
                    res.strings[key] = {"text": ln.text, "speaker": ln.speaker,
                                        "voice": ln.voice}
    return res


def write(strings: dict[str, dict], dest) -> None:
    """One key per line so the files diff and grep well."""
    dest = Path(dest)
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_name(dest.name + ".part")
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write("{\n")
        items = list(strings.items())
        for i, (k, v) in enumerate(items):
            f.write(f"{json.dumps(k, ensure_ascii=False)}: "
                    f"{json.dumps(v, ensure_ascii=False)}"
                    f"{',' if i + 1 < len(items) else ''}\n")
        f.write("}\n")
    tmp.replace(dest)


def load(path) -> dict[str, dict]:
    with open(path, encoding="utf-8") as f:
        return json.load(f)
