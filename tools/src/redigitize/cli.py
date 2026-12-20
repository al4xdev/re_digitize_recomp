"""Command line: python -I -m redigitize <command> ..."""
from __future__ import annotations

import argparse
import collections
import json
import sys
import time
from pathlib import Path

from . import arcv as arcv_mod
from . import btx, kcap, strings
from . import iso as iso_mod
from . import layout as L
from . import setup as setup_mod
from . import vcdiff

LEGACY_USRDIR = L.REPO_ROOT / "game/jp/disc/PSP_GAME/USRDIR"


def _usrdir(args) -> Path:
    """--usrdir, else the disc extracted by `setup`, else game/jp/disc."""
    if getattr(args, "usrdir", None):
        return Path(args.usrdir)
    lay = L.Layout(L.DEFAULT_ROOT)
    if (lay.usrdir_jp / "ARCV0.BIN").is_file():
        return lay.usrdir_jp
    if (lay.usrdir_en / "ARCV0.BIN").is_file():
        return lay.usrdir_en
    return LEGACY_USRDIR


def _open(args) -> arcv_mod.Arcv:
    root = _usrdir(args)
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


def cmd_text(args) -> int:
    out = Path(args.out)
    total = files = 0
    samples: list[str] = []
    with _open(args) as a:
        for e in a.info.entries:
            rows = []
            for path, chunk, extra in strings.chunks(a.read(e)):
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


def _fail(msg: str) -> int:
    print(f"error: {msg}", file=sys.stderr)
    return 1


def cmd_setup(args) -> int:
    try:
        setup_mod.run_setup(Path(args.iso), args.patch, Path(args.out))
    except setup_mod.SetupError as e:
        return _fail(str(e))
    return 0


def cmd_doctor(args) -> int:
    ready = setup_mod.run_doctor(Path(args.out), Path(args.iso) if args.iso else None)
    return 0 if ready else 1


def cmd_iso_list(args) -> int:
    with iso_mod.Iso(args.iso) as i:
        for e in i.entries():
            print(f"{'d' if e.is_dir else '-'} {e.size:>12} {e.path}")
    return 0


def cmd_iso_extract(args) -> int:
    with iso_mod.Iso(args.iso) as i:
        try:
            n, total = i.extract(args.out, only=args.file)
        except FileNotFoundError as e:
            return _fail(f"not in the image: {e}")
    print(f"extracted {n} files, {total} bytes -> {args.out}")
    return 0


def cmd_patch_apply(args) -> int:
    t = time.time()
    try:
        n = vcdiff.apply(args.delta, args.source, args.out)
    except vcdiff.VcdiffError as e:
        return _fail(f"{args.delta}: {e}")
    print(f"wrote {n} bytes -> {args.out} ({time.time() - t:.1f}s)")
    print("sha256", L.sha256_file(args.out))
    return 0


def cmd_strings_export(args) -> int:
    res = strings.export(_usrdir(args))
    strings.write(res.strings, args.out)
    print(f"{len(res.strings)} strings ({res.repeats} repeated ids suffixed) "
          f"-> {args.out}")
    return 0


def cmd_strings_show(args) -> int:
    base = Path(args.root) / "strings"
    found = False
    for lang in ("ja", "en"):
        path = base / f"{lang}.json"
        if not path.is_file():
            print(f"{lang}: {path} missing (run setup)")
            continue
        table = strings.load(path)
        v = table.get(args.id)
        if v is None:
            print(f"{lang}: (no such id)")
            near = [k for k in table if k.startswith(args.id)][:5]
            for k in near:
                print(f"  did you mean {k}")
            continue
        found = True
        print(f"{lang}: speaker={v['speaker']} voice={v['voice']}")
        print("  " + v["text"].replace("\n", "\n  "))
    return 0 if found else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        prog="redigitize",
        description="Digimon World Re:Digitize (PSP) developer tool; start with "
                    "`setup --iso PATH`, then `doctor`.")
    ap.add_argument("--usrdir", default=None,
                    help="directory holding ARCV0.BIN and ARCVINFO.BIN "
                         "(default: the disc extracted by setup, else game/jp/disc/...)")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("setup", help="verify the disc, extract, apply the English "
                                     "patch, export strings (idempotent)")
    p.add_argument("--iso", required=True,
                   help="Japanese UMD/PSN ISO or Operation Decoded v1.1 patched ISO (NPJH-50588)")
    p.add_argument("--patch", choices=L.PATCH_CHOICES, default="sub",
                   help="sub = Japanese voices + English subtitles (default), "
                        "dub = English voices, none = Japanese only")
    p.add_argument("--out", default=str(L.DEFAULT_ROOT), help="data root (default: .local)")
    p.set_defaults(fn=cmd_setup)

    p = sub.add_parser("doctor", help="show what is set up and how to fix the rest")
    p.add_argument("--iso", help="ISO to check (default: game/jp/*.iso)")
    p.add_argument("--out", default=str(L.DEFAULT_ROOT))
    p.set_defaults(fn=cmd_doctor)

    sub.add_parser("info", help="validate the archive and print stats").set_defaults(fn=cmd_info)
    p = sub.add_parser("extract", help="extract every ARCV0 entry")
    p.add_argument("--out", default=".dumps/data/arcv")
    p.set_defaults(fn=cmd_extract)
    p = sub.add_parser("text", help="dump BTX text per archive entry as JSON lines")
    p.add_argument("--out", default=".dumps/data/text")
    p.add_argument("--samples", type=int, default=10)
    p.set_defaults(fn=cmd_text)

    p = sub.add_parser("iso", help="read PSP ISOs").add_subparsers(dest="sub", required=True)
    q = p.add_parser("list")
    q.add_argument("iso")
    q.set_defaults(fn=cmd_iso_list)
    q = p.add_parser("extract")
    q.add_argument("iso")
    q.add_argument("--out", required=True)
    q.add_argument("--file", help="extract only this path (e.g. PSP_GAME/SYSDIR/EBOOT.BIN)")
    q.set_defaults(fn=cmd_iso_extract)

    p = sub.add_parser("patch", help="VCDIFF/xdelta patches").add_subparsers(
        dest="sub", required=True)
    q = p.add_parser("apply")
    q.add_argument("--source", required=True)
    q.add_argument("--delta", required=True)
    q.add_argument("--out", required=True)
    q.set_defaults(fn=cmd_patch_apply)

    p = sub.add_parser("strings", help="flat JSON string tables").add_subparsers(
        dest="sub", required=True)
    q = p.add_parser("export")
    q.add_argument("--usrdir", default=argparse.SUPPRESS)
    q.add_argument("--lang", required=True, help="label only (ja, en, ...); informational")
    q.add_argument("--out", required=True)
    q.set_defaults(fn=cmd_strings_export)
    q = p.add_parser("show", help="print one string in ja and en")
    q.add_argument("id", help='"<entry>#<chunk>#<text id>"')
    q.add_argument("--root", default=str(L.DEFAULT_ROOT))
    q.set_defaults(fn=cmd_strings_show)

    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
