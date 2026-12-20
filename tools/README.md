# tools/ - Re:Digitize (PSP) data tools

One developer tool (Python >= 3.10, standard library only, managed with `uv`)
that sets up everything built from the player's own disc and wraps the readers
for the game's archive and text formats. Game files are read-only inputs;
nothing generated is committed.

## Quick start

From the repository root, with a Japanese ISO (NPJH-50588, UMD or PSN) or an Operation Decoded v1.1 patched ISO anywhere:

```sh
uv run --project tools python -I -m redigitize setup --iso <path-to-iso>
uv run --project tools python -I -m redigitize doctor
```

`setup` inspects the ISO, extracts the disc, applies the matching English fan
translation delta from `third_party/operation-decoded/` (or detects that the
translation patch was already applied and skips patching), and exports the
strings. It is idempotent: steps whose outputs already exist with the right
hashes are skipped. Everything lands under one gitignored root, `.local/`:

```text
.local/disc/jp/             extracted Japanese disc
.local/disc/en/             extracted patched disc
.local/iso/redigitize_en.iso   patched ISO (sha256-verified)
.local/strings/ja.json, en.json
```

`-I` keeps the interpreter from importing anything from the working directory.
Run the tests with `uv run --project tools python -I -m unittest discover -s tools/tests -v`.

## Subcommands

| Command | What it does |
|---|---|
| `setup --iso PATH [--patch sub\|dub\|none] [--out DIR]` | Inspect the ISO, extract, patch, export strings. `sub` (default) = Japanese voices + English text, `dub` = English voices, `none` = Japanese only. Accepts clean Japanese UMD and PSN ISOs, detects pre-patched Operation Decoded v1.1 ISOs automatically, and allows `--patch none` on compatible modified Japanese ISOs. |
| `doctor [--iso PATH] [--out DIR]` | Shows what is set up and what is missing, with the command that fixes each item. Exit code 1 when something is missing. |
| `iso list ISO` / `iso extract ISO --out DIR [--file PATH]` | PSP ISO 9660 reader (bsdtar cannot open these). |
| `patch apply --source F --delta F --out F` | Apply an xdelta3/VCDIFF patch (streaming, Adler-32 verified). |
| `strings export [--usrdir DIR] --lang xx --out FILE` | Export every BTX string of an extracted disc. |
| `strings show ID [--root DIR]` | Print one string in `ja` and `en` from `<root>/strings/`. |
| `info`, `extract --out DIR`, `text --out DIR` | Archive stats / raw entries / per-entry JSON lines. |

`--usrdir DIR` (before `info`/`extract`/`text`) selects the `USRDIR` to read; the
default is `.local/disc/jp/PSP_GAME/USRDIR`, else `game/jp/disc/PSP_GAME/USRDIR`.

### String table format

`strings export` writes one JSON object, one key per line, keyed by a stable id:

```text
"<archive entry path>#<chunk path>#<text id>": {"text": str, "speaker": int|null, "voice": int|null}
```

- archive entry path: name in `ARCVINFO.BIN`, e.g. `map/text/x.pack`
- chunk path: dotted KCAP child indices to the BTX chunk (empty when the entry is itself a BTX)
- text id: the BTX entry id; when an id repeats inside a chunk (5 cases, same in
  JP and EN) the n-th repeat gets the suffix `.n`, e.g. `...#6#100.1`
- `speaker` / `voice` come from the BTX tail (null when the chunk has none)

The Japanese and English tables share ids, so `strings show` lines them up.
Counts on NPJH-50588: 17,379 ja, 17,416 en (the translation adds strings).

## Modules (`src/redigitize/`)

- `vcdiff.py` - VCDIFF (RFC 3284) decoder; windows streamed, source read by offset.
- `iso.py` - ISO 9660 reader/extractor.
- `layout.py` - paths under the data root, known hashes.
- `setup.py` - `setup` and `doctor` logic.
- `strings.py` - string table export/load.
- `arcv.py` - `ARCVINFO.BIN` (magic `VCRA`) table + `ARCV0.BIN` payload access.
- `kcap.py` - nested `KCAP` container parser; classifies children by magic.
- `btx.py` - `BTX ` UTF-16LE text tables (both layouts), with speaker/voice tail.
- `cli.py` - argument parsing and the subcommands.

Struct layouts are documented in each module docstring.

## Patch verification (measured)

- `sub` delta applied to the clean JP ISO gives a 1,044,400,128 byte ISO whose
  sha256 equals the independent reference image (`b5eb7bdb...3c9a`) byte for
  byte; all 125 windows pass their Adler-32. About 1.5 s. The extracted
  `EBOOT.BIN` (`281076c9...16e9`, a plain ELF, not `~PSP`) and `ARCVINFO.BIN`
  (`00941df7...51c6`) match too.
- `dub` gives `423fa452...073f` (no outside reference image to compare with).

## Verified (against the NPJH-50588 data)

- ARCVINFO: 2903 entries, 24 bytes each at 0x20; NUL-terminated ASCII paths in a
  string pool; payload offset = `offset_units * 0x800`. All entries fit inside
  ARCV0, none overlap, all are 0x800-aligned (padding totals ~3.3 MB).
- No compression at the archive or KCAP level: sizes are exact and payload magics
  are intact (KCAP 1286, GMIO 1052, CSF 492, RIFF 49 at top level).
- Magic counts reproduce the raw-byte scan exactly once KCAPs are walked:
  GMIO 8929 nested + 1052 top = 9981; BTX 3659 nested + 2 top = 3661.
  KCAP 41730 + 1286 = 43016 (raw scan: 43022, six matches not reached via entry tables, cause not investigated).
  TTPO (7665) sits inside typed raw blocks (not direct KCAP children).
- BTX: 3661 chunks parse cleanly, 17,379 strings, no decoding errors.

## English fan patch quirks (handled)

- `camp/EndrollPack.pack`: KCAP header size field is stale (smaller than the last
  child's end) and its BTX has string pointers past the chunk end, into the tail of
  the entry. `kcap.parse` extends the size to the child table; `btx.parse(extra=...)`
  reads strings from the bytes after the chunk. JP output is unchanged.

## Not understood / unverified

- Meaning of the 32-byte `MARV` per-entry records and the 24-byte "extra" records
  (u32, u32, 16 opaque bytes) referenced from the entry table.
- KCAP `flags` field; semantics of the typed blocks (`HSMP`, `GMIP`, `XFEP`, ...).
- BTX tail `voice_line` is exported as the raw dword; in 29 strings the tail's own
  id differs from the entry id (exported as `tail_id`), and one chunk has a short
  tail. `.e` files (script bytecode?) and `CSF` audio are only extracted.
- Re-packing is not implemented.

## Credits

Format knowledge cross-checked against two third-party projects used strictly as
documentation (no code copied): SoraLeon's Digimon World Re:Digitize Tool Suite
(PSP) and SydMontague's DecodeTools (3DS sister game). All offsets here were
re-measured on the PSP data.

The English translation applied by `setup` is by Operation Decoded (v1.1, CC BY-NC-ND 4.0);
see `third_party/operation-decoded/README.md`.
