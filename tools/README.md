# tools/ - Re:Digitize (PSP) data tools

Our own readers for the game's archive and text formats (Python >= 3.10, standard
library only, managed with `uv`). Game files are read-only inputs; outputs go to
`.dumps/data/` (gitignored).

## Run

From the repository root, with the disc files at `game/jp/disc/PSP_GAME/USRDIR/`
(`-I` keeps the interpreter from importing anything from the working directory):

```sh
uv sync --project tools
uv run --project tools python -I -m redigitize info                      # validate + stats
uv run --project tools python -I -m redigitize extract --out .dumps/data/arcv
uv run --project tools python -I -m redigitize text    --out .dumps/data/text
uv run --project tools python -I -m unittest discover -s tools/tests -v
```

Use `--usrdir DIR` (before the subcommand) for a different location.

## Modules (`src/redigitize/`)

- `arcv.py` - `ARCVINFO.BIN` (magic `VCRA`) table + `ARCV0.BIN` payload access.
- `kcap.py` - nested `KCAP` container parser; classifies children by magic.
- `btx.py` - `BTX ` UTF-16LE text tables (both layouts), with speaker/voice tail.
- `cli.py` - `info`, `extract`, `text`.

Struct layouts are documented in each module docstring.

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
