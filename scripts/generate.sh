#!/usr/bin/env bash
# Recompile the game's executable into the AOT corpus.
#
#   scripts/generate.sh [build_dir]
#
# Needs the decrypted executable that `ReDigitizeNative --install <image.iso>`
# writes into the per-user data directory, or one named explicitly:
#
#   REDIGITIZE_EBOOT      path to the decrypted EBOOT.ELF
#   REDIGITIZE_GAME_DIR   directory that holds EBOOT.ELF
#   REDIGITIZE_DATA_DIR   the data directory the host was run with
#
# Output: generated/ (the C++ units) and analysis/ (the analyser's report).
# Neither is ever committed.
#
# Generating takes a couple of minutes. Compiling what it produces takes
# hours; read PortableKit's docs/BRINGING_UP_A_GAME.md before waiting for it,
# because the interpreter runs the game without any of this.
set -euo pipefail

repo_dir="$(cd "$(dirname "$0")/.." && pwd)"
build_dir="${1:-$repo_dir/out}"

elf="${REDIGITIZE_EBOOT:-}"
if [[ -z "$elf" ]]; then
    for candidate in \
        "${REDIGITIZE_GAME_DIR:-}/EBOOT.ELF" \
        "${REDIGITIZE_DATA_DIR:-}/EBOOT.ELF" \
        "$HOME/Library/Application Support/ReDigitize/DigimonWorldReDigitize/EBOOT.ELF" \
        "${XDG_DATA_HOME:-$HOME/.local/share}/ReDigitize/DigimonWorldReDigitize/EBOOT.ELF"; do
        if [[ -f "$candidate" ]]; then elf="$candidate"; break; fi
    done
fi
if [[ ! -f "$elf" ]]; then
    echo "error: no prepared executable found." >&2
    echo "Run '$build_dir/bin/ReDigitizeNative --install <image.iso>' first," >&2
    echo "or set REDIGITIZE_EBOOT to the decrypted EBOOT.ELF." >&2
    exit 1
fi

cmake --build "$build_dir" --target psp_analyze psp_recomp
mkdir -p "$repo_dir/analysis" "$repo_dir/generated"
"$build_dir/portablekit/psp_analyze" "$elf" "$repo_dir/analysis/report.json"
# Regenerated in place: psp_recomp rewrites only units whose text changed and
# removes units that no longer exist, so unchanged units keep their timestamps
# and are not recompiled.
"$build_dir/portablekit/psp_recomp" "$elf" --auto "$repo_dir/generated"

echo
echo "What the recompiler could not lower (count, instruction):"
grep -rho 'unsupported(0x[0-9A-Fa-f]*u, 0x[0-9A-Fa-f]*u, "[^"]*"' "$repo_dir/generated"/*.cpp \
    | sed 's/.*"\(.*\)"/\1/' | sort | uniq -c | sort -rn
