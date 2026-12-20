"""`setup` and `doctor`: prepare / inspect everything built from the player's disc."""
from __future__ import annotations

import hashlib
import shutil
import struct
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

from . import iso as iso_mod
from . import layout as L
from . import strings, vcdiff

Log = Callable[[str], None]
SETUP_CMD = "uv run --project tools python -I -m redigitize setup --iso <path-to-iso>"


class SetupError(RuntimeError):
    pass


@dataclass(frozen=True)
class IsoInspection:
    kind: str                 # "clean_jp", "pre_patched_en", or "modified_jp"
    sha256: str
    clean_disc: L.CleanDisc | None = None
    applied_patch: str | None = None


def _parse_sfo_disc_id(sfo: bytes) -> str | None:
    if len(sfo) < 20 or sfo[:4] != b"\x00PSF":
        return None
    _, key_off, data_off, count = struct.unpack_from("<IIII", sfo, 4)
    for i in range(count):
        off = 20 + i * 16
        if off + 16 > len(sfo):
            break
        k_off, fmt, d_len, _, d_off = struct.unpack_from("<HHIII", sfo, off)
        ks = key_off + k_off
        if ks >= len(sfo) or fmt != 0x0204:
            continue
        end = sfo.find(b"\x00", ks)
        if end < 0:
            continue
        if sfo[ks:end] == b"DISC_ID":
            raw = sfo[data_off + d_off:data_off + d_off + d_len]
            return raw.split(b"\x00", 1)[0].decode("ascii", "replace")
    return None


def inspect_iso(path: Path) -> IsoInspection:
    """Classify `path` as a clean Japanese disc, a pre-patched Operation Decoded
    disc, or a modified Japanese disc, raising SetupError if incompatible."""
    if not path.is_file():
        raise SetupError(f"ISO not found: {path}")
    got = L.sha256_file(path)
    if got in L.CLEAN_JP_DISCS:
        return IsoInspection("clean_jp", got, clean_disc=L.CLEAN_JP_DISCS[got])

    try:
        with iso_mod.Iso(path) as i:
            disc_id = None
            try:
                disc_id = _parse_sfo_disc_id(i.read_file("PSP_GAME/PARAM.SFO"))
            except FileNotFoundError:
                pass
            if disc_id is not None and disc_id != L.DISC_ID:
                raise SetupError(
                    f"{path}: unsupported disc id {disc_id} (expected {L.DISC_ID})"
                )
            eboot = i.read_file("PSP_GAME/SYSDIR/EBOOT.BIN")
            eboot_sha = hashlib.sha256(eboot).hexdigest()
            if (eboot[:4] == b"\x7fELF" and eboot_sha == L.EN_EBOOT_SHA256) or (
                got in L.ALL_EN_ISO_SHA256
            ):
                variant = L.ALL_EN_ISO_SHA256.get(got)
                if variant is None:
                    try:
                        ai_sha = hashlib.sha256(
                            i.read_file("PSP_GAME/USRDIR/ARCVINFO.BIN")
                        ).hexdigest()
                        variant = L.EN_ARCVINFO_BY_HASH.get(ai_sha, "sub")
                    except FileNotFoundError:
                        variant = "sub"
                return IsoInspection("pre_patched_en", got, applied_patch=variant)

            if (
                disc_id == L.DISC_ID
                and len(eboot) >= 0x150
                and eboot[:4] == b"~PSP"
                and struct.unpack_from("<I", eboot, 0xD0)[0] == L.DECRYPTION_TAG
            ):
                return IsoInspection("modified_jp", got)

            head = eboot[:4]
    except SetupError:
        raise
    except (iso_mod.IsoError, FileNotFoundError, OSError):
        raise SetupError(
            f"{path}: sha256 {got} does not match a known disc\n"
            "  it is not a readable PSP ISO"
        ) from None

    if head == b"\x7fELF":
        reason = (
            "this ISO is already modified/patched with an unsupported ELF "
            "executable; use a clean Japanese ISO (UMD or PSN) or an Operation "
            "Decoded v1.1 patched ISO"
        )
    else:
        reason = "it is not a clean Japanese disc (NPJH-50588 UMD or PSN)"
    raise SetupError(f"{path}: sha256 {got} does not match a supported disc\n  {reason}")


def check_jp_iso(path: Path) -> L.CleanDisc:
    """Raise SetupError unless `path` is a clean Japanese disc (UMD or PSN)."""
    info = inspect_iso(path)
    if info.kind == "clean_jp" and info.clean_disc is not None:
        return info.clean_disc
    if info.kind == "pre_patched_en":
        raise SetupError(
            f"{path}: this ISO is already modified/patched (Operation Decoded v1.1 "
            f"{info.applied_patch}); `run_setup` accepts it directly"
        )
    raise SetupError(f"{path}: it is not the clean Japanese disc (NPJH-50588)")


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


def _patched_iso_ok(lay: L.Layout, variant: str, expected_sha256: str) -> bool:
    try:
        if lay.iso_en_variant.read_text().strip() != variant:
            return False
    except OSError:
        return False
    return lay.iso_en.is_file() and L.sha256_file(lay.iso_en) == expected_sha256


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

    log(f"checking {iso} (sha256) ...")
    info = inspect_iso(iso)

    if info.kind == "pre_patched_en":
        applied = info.applied_patch or "sub"
        log(f"[ ok ] pre-patched English disc detected (Operation Decoded v1.1, "
            f"{applied}); skipping xdelta patch")
        if _patched_iso_ok(lay, applied, info.sha256):
            log(f"[skip] pre-patched ISO ({applied}): {lay.iso_en} already matches")
        else:
            t = time.time()
            lay.iso_en.parent.mkdir(parents=True, exist_ok=True)
            if not (lay.iso_en.is_file() and os_samefile(iso, lay.iso_en)):
                shutil.copyfile(iso, lay.iso_en)
            lay.iso_en_variant.write_text(applied + "\n")
            log(f"[done] staged pre-patched ISO ({applied}) -> {lay.iso_en} "
                f"({time.time() - t:.1f}s)")
        _extract(lay.iso_en, lay.disc_en, f"pre-patched disc ({applied})", log)
        if lay.usrdir_jp.joinpath("ARCV0.BIN").is_file():
            _export_strings(lay.usrdir_jp, lay.strings_ja, "ja", log)
        else:
            log("[skip] Japanese disc / strings ja: source ISO is already patched")
        _export_strings(lay.usrdir_en, lay.strings_en, "en", log)
        log("setup finished; run `doctor` to see the state")
        return

    if info.kind == "modified_jp":
        if patch != "none":
            raise SetupError(
                f"{iso}: modified Japanese disc cannot take the {patch!r} xdelta "
                "patch; pass an unmodified UMD or PSN ISO, or use --patch none"
            )
        log("[ ok ] modified Japanese disc (NPJH-50588); extracting without patch")
        _extract(iso, lay.disc_jp, "Japanese disc", log)
        _export_strings(lay.usrdir_jp, lay.strings_ja, "ja", log)
        log("setup finished; run `doctor` to see the state")
        return

    assert info.clean_disc is not None
    disc = info.clean_disc
    delta = L.patch_file(patch, disc.md5) if patch != "none" else None
    if delta is not None and not delta.is_file():
        raise SetupError(f"patch file missing: {delta}")

    log(f"[ ok ] clean Japanese {disc.label} disc (NPJH-50588)")
    _extract(iso, lay.disc_jp, f"Japanese disc ({disc.label})", log)
    if delta is not None:
        expected_en_sha = disc.en_iso_sha256[patch]
        if _patched_iso_ok(lay, patch, expected_en_sha):
            log(f"[skip] patched ISO ({patch}): {lay.iso_en} has the expected hash")
        else:
            t = time.time()
            n = vcdiff.apply(delta, iso, lay.iso_en)
            got = L.sha256_file(lay.iso_en)
            if got != expected_en_sha:
                raise SetupError(f"patched ISO hash {got} != expected {expected_en_sha}")
            lay.iso_en_variant.write_text(patch + "\n")
            log(f"[done] patched ISO ({patch}): {n} bytes, sha256 verified -> "
                f"{lay.iso_en} ({time.time() - t:.1f}s)")
        _extract(lay.iso_en, lay.disc_en, "patched disc", log)
    _export_strings(lay.usrdir_jp, lay.strings_ja, "ja", log)
    if delta is not None:
        _export_strings(lay.usrdir_en, lay.strings_en, "en", log)
    log("setup finished; run `doctor` to see the state")


def os_samefile(a: Path, b: Path) -> bool:
    try:
        return a.samefile(b)
    except OSError:
        return False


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
    iso_info: IsoInspection | None = None
    if iso is None or not iso.is_file():
        if lay.iso_en.is_file():
            log(f"[skip] source ISO (--iso not given; {lay.iso_en} is present)")
        else:
            row(False, "Disc ISO (game/jp/*.iso or --iso)",
                "put a clean Japanese or Operation Decoded ISO anywhere and run: " + SETUP_CMD)
    else:
        try:
            iso_info = inspect_iso(iso)
            if iso_info.kind == "clean_jp" and iso_info.clean_disc is not None:
                row(True, f"Japanese {iso_info.clean_disc.label} ISO {iso} (sha256 matches)")
            elif iso_info.kind == "pre_patched_en":
                row(True, f"Pre-patched English ISO {iso} (Operation Decoded v1.1, {iso_info.applied_patch})")
            else:
                row(True, f"Modified Japanese ISO {iso} (unpatched mode only)")
        except SetupError as e:
            row(False, str(e), "obtain a supported NPJH-50588 ISO, then run: " + SETUP_CMD)

    for md5 in (L.JP_MD5, L.JP_PSN_MD5):
        for v in ("sub", "dub"):
            p = L.patch_file(v, md5)
            row(p.is_file(), f"English patch file ({v}): {p.name}",
                "restore third_party/operation-decoded/ from git: git checkout -- third_party")

    fix = SETUP_CMD
    en_ok = lay.iso_en.is_file() and lay.iso_en_variant.is_file()
    variant = lay.iso_en_variant.read_text().strip() if en_ok else ""
    jp_present = lay.usrdir_jp.joinpath("ARCV0.BIN").is_file()
    pre_patched_only = en_ok and not jp_present and (iso_info is None or iso_info.kind == "pre_patched_en")

    if pre_patched_only:
        log(f"[skip] Japanese disc / strings ja (initialized from pre-patched ISO)")
    else:
        row(jp_present, f"Japanese disc extracted: {lay.disc_jp}", fix)
        row(lay.strings_ja.is_file(), f"strings ja: {lay.strings_ja}", fix)

    row(en_ok, f"patched ISO: {lay.iso_en}" + (f" (patch {variant})" if variant else ""), fix)
    row(lay.usrdir_en.joinpath("ARCV0.BIN").is_file(), f"patched disc extracted: {lay.disc_en}", fix)
    row(lay.strings_en.is_file(), f"strings en: {lay.strings_en}", fix)
    row(L.BUILD_BIN.is_file(), f"native build: {L.BUILD_BIN}",
        "cmake -S . -B out && cmake --build out -j")
    return ok_all
