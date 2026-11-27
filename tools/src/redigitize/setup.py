"""`setup` and `doctor`: prepare / inspect everything built from the player's disc."""
from __future__ import annotations

import time
from pathlib import Path
from typing import Callable

from . import iso as iso_mod
from . import layout as L
from . import strings, vcdiff

Log = Callable[[str], None]
SETUP_CMD = "uv run --project tools python -I -m redigitize setup --iso <path-to-japanese-iso>"


class SetupError(RuntimeError):
    pass


def check_jp_iso(path: Path) -> None:
    """Raise SetupError unless `path` is the clean Japanese disc."""
    if not path.is_file():
        raise SetupError(f"ISO not found: {path}")
    got = L.sha256_file(path)
    if got == L.JP_SHA256:
        return
    reason = ""
    try:
        with iso_mod.Iso(path) as i:
            head = i.read_file("PSP_GAME/SYSDIR/EBOOT.BIN")[:4]
        if head == b"\x7fELF":
            reason = ("this ISO is already modified/patched (its EBOOT.BIN is a "
                      "plain ELF instead of ~PSP); use the original Japanese "
                      "ISO, the English translation is applied automatically")
    except (iso_mod.IsoError, FileNotFoundError, OSError):
        reason = "it is not a readable PSP ISO"
    if not reason:
        reason = "it is not the clean Japanese disc (NPJH-50588)"
    raise SetupError(f"{path}: sha256 {got} does not match the expected "
                     f"{L.JP_SHA256}\n  {reason}")


def disc_complete(isofile: Path, dest: Path) -> bool:
    """Every file of the ISO exists under dest with the same size."""
    if not dest.is_dir():
        return False
    with iso_mod.Iso(isofile) as i:
        for e in i.entries():
            if e.is_dir:
                continue
            p = dest / e.path
            if not p.is_file() or p.stat().st_size != e.size:
                return False
    return True


def _extract(isofile: Path, dest: Path, label: str, log: Log) -> None:
    if disc_complete(isofile, dest):
        log(f"[skip] {label}: already extracted in {dest}")
        return
    t = time.time()
    with iso_mod.Iso(isofile) as i:
        n, total = i.extract(dest)
    log(f"[done] {label}: {n} files, {total} bytes -> {dest} ({time.time() - t:.1f}s)")


def _patched_iso_ok(lay: L.Layout, variant: str) -> bool:
    try:
        if lay.iso_en_variant.read_text().strip() != variant:
            return False
    except OSError:
        return False
    return (lay.iso_en.is_file()
            and L.sha256_file(lay.iso_en) == L.EN_ISO_SHA256[variant])


def _export_strings(usrdir: Path, dest: Path, label: str, log: Log) -> None:
    newest = max((usrdir / n).stat().st_mtime for n in ("ARCV0.BIN", "ARCVINFO.BIN"))
    if dest.is_file() and dest.stat().st_mtime >= newest:
        log(f"[skip] strings {label}: {dest} is up to date")
        return
    t = time.time()
    res = strings.export(usrdir)
    strings.write(res.strings, dest)
    log(f"[done] strings {label}: {len(res.strings)} strings -> {dest} "
        f"({time.time() - t:.1f}s)")


def run_setup(iso: Path, patch: str, root: Path, log: Log = print) -> None:
    lay = L.Layout(root)
    if patch not in L.PATCH_CHOICES:
        raise SetupError(f"unknown patch {patch!r}")
    delta = L.patch_file(patch) if patch != "none" else None
    if delta is not None and not delta.is_file():
        raise SetupError(f"patch file missing: {delta}")
    log(f"checking {iso} (sha256) ...")
    check_jp_iso(iso)
    log("[ ok ] clean Japanese disc (NPJH-50588)")
    _extract(iso, lay.disc_jp, "Japanese disc", log)
    if delta is not None:
        if _patched_iso_ok(lay, patch):
            log(f"[skip] patched ISO ({patch}): {lay.iso_en} has the expected hash")
        else:
            t = time.time()
            n = vcdiff.apply(delta, iso, lay.iso_en)
            got = L.sha256_file(lay.iso_en)
            if got != L.EN_ISO_SHA256[patch]:
                raise SetupError(f"patched ISO hash {got} != expected "
                                 f"{L.EN_ISO_SHA256[patch]}")
            lay.iso_en_variant.write_text(patch + "\n")
            log(f"[done] patched ISO ({patch}): {n} bytes, sha256 verified -> "
                f"{lay.iso_en} ({time.time() - t:.1f}s)")
        _extract(lay.iso_en, lay.disc_en, "patched disc", log)
    _export_strings(lay.usrdir_jp, lay.strings_ja, "ja", log)
    if delta is not None:
        _export_strings(lay.usrdir_en, lay.strings_en, "en", log)
    log("setup finished; run `doctor` to see the state")


def _find_iso() -> Path | None:
    found = sorted((L.REPO_ROOT / "game" / "jp").glob("*.iso"))
    return found[0] if found else None


def run_doctor(root: Path, iso: Path | None, log: Log = print) -> bool:
    """Print the state of every setup output; returns True when all is ready."""
    lay = L.Layout(root)
    ok_all = True

    def row(ok: bool, what: str, fix: str = "") -> None:
        nonlocal ok_all
        ok_all &= ok
        log(f"[{' ok ' if ok else 'MISSING'}] {what}")
        if not ok and fix:
            log(f"          fix: {fix}")

    iso = iso or _find_iso()
    if iso is None or not iso.is_file():
        row(False, "Japanese ISO (game/jp/*.iso or --iso)",
            "put the original Japanese ISO anywhere and run: " + SETUP_CMD)
    else:
        try:
            check_jp_iso(iso)
            row(True, f"Japanese ISO {iso} (sha256 matches)")
        except SetupError as e:
            row(False, str(e), "obtain the original Japanese ISO, then run: " + SETUP_CMD)
    for v in ("sub", "dub"):
        p = L.patch_file(v)
        row(p.is_file(), f"English patch file ({v}): {p.name}",
            "restore third_party/operation-decoded/ from git: git checkout -- third_party")
    fix = SETUP_CMD
    row(lay.usrdir_jp.joinpath("ARCV0.BIN").is_file(), f"Japanese disc extracted: {lay.disc_jp}", fix)
    en_ok = lay.iso_en.is_file() and lay.iso_en_variant.is_file()
    variant = lay.iso_en_variant.read_text().strip() if en_ok else ""
    row(en_ok, f"patched ISO: {lay.iso_en}" + (f" (patch {variant})" if variant else ""), fix)
    row(lay.usrdir_en.joinpath("ARCV0.BIN").is_file(), f"patched disc extracted: {lay.disc_en}", fix)
    row(lay.strings_ja.is_file(), f"strings ja: {lay.strings_ja}", fix)
    row(lay.strings_en.is_file(), f"strings en: {lay.strings_en}", fix)
    row(L.BUILD_BIN.is_file(), f"native build: {L.BUILD_BIN}",
        "cmake -S . -B out && cmake --build out -j")
    return ok_all
