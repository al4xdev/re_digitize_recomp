"""Command line: python -I -m redigitize <command> ..."""
from __future__ import annotations

import argparse
import collections
import json
import sys
from pathlib import Path

from . import arcv as arcv_mod
from . import btx, kcap

DEFAULT_ROOT = "game/jp/disc/PSP_GAME/USRDIR"


def _open(args) -> arcv_mod.Arcv:
    root = Path(args.usrdir)
    return arcv_mod.Arcv(root / "ARCV0.BIN", root / "ARCVINFO.BIN")


def cmd_info(args) -> int:
    with _open(args) as a:
        i = a.info
        print(f"entries={i.count} unit=0x{i.unit:x} version=0x{i.version:x} "
              f"arcv0_size={a.size}")
        problems = i.validate(a.size)
        print("tiling problems:", len(problems))
        for p in problems[:10]:
            print("  ", p)
        counts: collections.Counter = collections.Counter()
        for e in i.entries:
            d = a.read(e)
            m = d[:4]
            counts["top:" + (m.decode("ascii", "replace")
                             if m in (b"KCAP", b"GMIO", b"CSF ", b"RIFF")
                             else "other")] += 1
            if m == b"KCAP":
                for _p, n, _par in kcap.walk(kcap.parse(d)):
                    counts["nested:" + n.kind] += 1
        for k, v in sorted(counts.items()):
            print(f"  {k}: {v}")
    return 0


def cmd_extract(args) -> int:
    out = Path(args.out)
    with _open(args) as a:
        n = total = 0
        for e in a.info.entries:
            dest = out / arcv_mod.safe_relpath(e.name)
            data = a.read(e)
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
            n += 1
            total += len(data)
    print(f"extracted {n} files, {total} bytes -> {out}")
    return 0


def _chunks(entry_data: bytes):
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


def cmd_text(args) -> int:
    out = Path(args.out)
    total = files = 0
    samples: list[str] = []
    with _open(args) as a:
        for e in a.info.entries:
            rows = []
            for path, chunk, extra in _chunks(a.read(e)):
                for ln in btx.parse(chunk, extra):
                    row = {"chunk": path, "id": ln.id,
                           "speaker": ln.speaker, "voice": ln.voice,
                           "text": ln.text}
                    if ln.tail_id is not None and ln.tail_id != ln.id:
                        row["tail_id"] = ln.tail_id
                    rows.append(row)
            if not rows:
                continue
            dest = out / (str(arcv_mod.safe_relpath(e.name)) + ".jsonl")
            dest.parent.mkdir(parents=True, exist_ok=True)
            with open(dest, "w", encoding="utf-8", newline="\n") as f:
                for r in rows:
                    f.write(json.dumps(r, ensure_ascii=False) + "\n")
            files += 1
            total += len(rows)
            if len(samples) < args.samples and any(r["text"] for r in rows):
                for r in rows:
                    if r["text"]:
                        samples.append(f"{e.name} {json.dumps(r, ensure_ascii=False)}")
                        break
    print(f"{total} strings in {files} files -> {out}")
    for s in samples:
        print(s)
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="redigitize")
    ap.add_argument("--usrdir", default=DEFAULT_ROOT,
                    help="directory holding ARCV0.BIN and ARCVINFO.BIN")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("info").set_defaults(fn=cmd_info)
    p = sub.add_parser("extract")
    p.add_argument("--out", default=".dumps/data/arcv")
    p.set_defaults(fn=cmd_extract)
    p = sub.add_parser("text")
    p.add_argument("--out", default=".dumps/data/text")
    p.add_argument("--samples", type=int, default=10)
    p.set_defaults(fn=cmd_text)
    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
