#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SUBMODULE_DIR="${ROOT_DIR}/portablekit"
PATCH_DIR="${ROOT_DIR}/patches/portablekit"

if [ ! -d "${SUBMODULE_DIR}/.git" ] && [ ! -f "${SUBMODULE_DIR}/.git" ]; then
    echo "error: portablekit submodule not initialized at ${SUBMODULE_DIR}" >&2
    exit 1
fi

shopt -s nullglob
patches=("${PATCH_DIR}"/*.patch)
shopt -u nullglob

if [ ${#patches[@]} -eq 0 ]; then
    echo "no patches found in ${PATCH_DIR}"
    exit 0
fi

dirty_files="$(git -C "${SUBMODULE_DIR}" status --porcelain | awk '{print $NF}')"

for patch in "${patches[@]}"; do
    name="$(basename "${patch}")"
    if git -C "${SUBMODULE_DIR}" apply --check "${patch}" >/dev/null 2>&1; then
        git -C "${SUBMODULE_DIR}" apply "${patch}"
        echo "applied ${name}"
    elif git -C "${SUBMODULE_DIR}" apply --reverse --check "${patch}" >/dev/null 2>&1; then
        echo "already applied ${name}"
    else
        overlapped=1
        while IFS= read -r f; do
            [ -z "${f}" ] && continue
            if ! printf '%s\n' "${dirty_files}" | grep -Fxq "${f}"; then
                overlapped=0
                break
            fi
        done < <(git -C "${SUBMODULE_DIR}" apply --numstat "${patch}" | awk '{print $3}')
        if [ "${overlapped}" -eq 1 ]; then
            echo "already applied (overlapped) ${name}"
        else
            echo "error: patch ${name} does not apply cleanly and is not already applied" >&2
            exit 1
        fi
    fi
done
