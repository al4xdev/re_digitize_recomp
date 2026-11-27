"""Pick the units of a second corpus that differ from the main one.

    select_patch_units.py <main_dir> <patched_dir> <out_dir>

Both directories are psp_recomp output of executables laid out alike (same load
base and size, so the same 16 KiB unit split). Every unit file whose text
differs is copied to out_dir, with:

  prelude.hpp       renames the symbols of those units, which would otherwise
                    collide with the main corpus's, and is included first in
                    each file (PortableKit's generated-patches/ contract);
  patch_registry.cpp  the patched registry cut down to those units plus the
                    import wrappers (the stubs a unit covers are registered
                    again after it, as in a whole corpus);
  recomp_units.hpp  the patched one, unchanged.

Units the patch leaves out keep the main corpus's code: a unit of the patched
one that chains into one of them links against the main corpus's symbol.
"""
import re
import shutil
import sys
from pathlib import Path


def unit_files(directory: Path) -> dict[int, Path]:
    found = {}
    for path in directory.glob("generated_unit_*.cpp"):
        found[int(path.stem.rsplit("_", 1)[1])] = path
    return found


def main() -> int:
    main_dir, patched_dir, out_dir = (Path(a) for a in sys.argv[1:4])
    main_units, patched_units = unit_files(main_dir), unit_files(patched_dir)
    if set(main_units) != set(patched_units):
        print(f"error: the unit splits differ ({len(main_units)} vs {len(patched_units)} units)", file=sys.stderr)
        return 1
    changed = sorted(i for i in patched_units if main_units[i].read_bytes() != patched_units[i].read_bytes())

    out_dir.mkdir(parents=True, exist_ok=True)
    # Stale units of an earlier run must not stay linked in.
    for stale in out_dir.glob("*.cpp"):
        stale.rename(Path("/tmp") / f"{out_dir.name}_{stale.name}.bak")
    for index in changed:
        shutil.copyfile(patched_units[index], out_dir / patched_units[index].name)

    renames = []
    for index in changed:
        renames += [f"recomp_unit_{index:04d}", f"recomp_unit_{index:04d}_entry", f"register_recomp_unit_{index}"]
    (out_dir / "prelude.hpp").write_text(
        "// Written by scripts/select_patch_units.py: keeps these units' symbols apart from the main corpus's.\n"
        "#pragma once\n" + "".join(f"#define {name} patch_{name}\n" for name in renames)
    )

    keep = {f"register_recomp_unit_{i}(runtime);" for i in changed}
    lines = []
    for line in (patched_dir / "generated_registry.cpp").read_text().splitlines():
        m = re.fullmatch(r"\s*(register_recomp_unit_\d+\(runtime\);)", line)
        if m and m.group(1) not in keep:
            continue
        lines.append(line)
    (out_dir / "patch_registry.cpp").write_text("\n".join(lines) + "\n")
    shutil.copyfile(patched_dir / "recomp_units.hpp", out_dir / "recomp_units.hpp")

    print(f"{len(changed)} of {len(patched_units)} units differ: {' '.join(map(str, changed))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
