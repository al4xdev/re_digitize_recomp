#!/usr/bin/env bash
# Recompile a patched edition of the executable (a fan translation of the same
# disc) and keep only what differs from the main corpus in generated/.
#
#   scripts/generate_patch_corpus.sh <key> <executable.elf> [build_dir]
#
# psp_recomp output for the whole executable goes to generated_<key>/ (ignored
# by git, kept so the next run rewrites only the units whose text changed); the
# units whose source differs from generated/'s go to generated-patches/<key>/,
# which portablekit_add_game() links into the program (PortableKit's
# host/patch_corpora.hpp). Compiling those, and only those, takes minutes
# instead of the hours the whole corpus takes. Needs generated/ from the
# profile's own executable, and a executable with the same load base and size.
set -euo pipefail

repo_dir="$(cd "$(dirname "$0")/.." && pwd)"
key="${1:?usage: $0 <key> <executable.elf> [build_dir]}"
elf="${2:?usage: $0 <key> <executable.elf> [build_dir]}"
build_dir="${3:-$repo_dir/out}"

cmake --build "$build_dir" --target psp_recomp
mkdir -p "$repo_dir/generated_$key"
"$build_dir/portablekit/psp_recomp" "$elf" --auto "$repo_dir/generated_$key"

python3 -I "$repo_dir/scripts/select_patch_units.py" \
    "$repo_dir/generated" "$repo_dir/generated_$key" "$repo_dir/generated-patches/$key"
