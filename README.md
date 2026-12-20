# ReDigitizeNative

Native port of *Digimon World Re:Digitize* (PSP, Japanese release `NPJH-50588`) via static recompilation with [PortableKit](https://github.com/zexk/PortableKit).

> **Early Testing Build:** This port is currently in an early testing stage and has not been thoroughly playtested yet. Bugs, visual glitches, and incomplete platform coverage are expected — see [docs/MISSING.md](docs/MISSING.md) for current status and known gaps.

## Legal Notice

This repository contains **no copyrighted game assets, executables, or extracted game text**. You must supply your own legally obtained PSP ISO of the Japanese release (`NPJH-50588`, UMD or PSN pressing).

The unmodified Operation Decoded English fan translation (v1.1) patch files in `third_party/operation-decoded/` are redistributed under **CC BY-NC-ND 4.0** and applied locally on your machine during installation.

## Building from Source

```bash
git clone --recursive <repo-url>
cd re_digitize_recomp
./scripts/apply_patches.sh
cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out -j2
```

If you have a decrypted `EBOOT.ELF` and want to regenerate the AOT recompiled C++ units:

```bash
./scripts/generate.sh <path-to-jp-EBOOT.ELF>
./scripts/generate_patch_corpus.sh <path-to-en-EBOOT.ELF>
```

## Installing & Running

Run the installer against your Japanese ISO (UMD or PSN) or an ISO that already has the Operation Decoded v1.1 patch applied:

```bash
./out/bin/ReDigitizeNative --install /path/to/Digimon_World_Re_Digitize_JP.iso
```

- By default, `--install` applies the Operation Decoded `sub` patch (English text, Japanese voices) to a clean UMD or PSN ISO.
- Use `--patch dub` for the dubbed patch or `--patch none` for an unpatched Japanese install.
- ISOs that already have the Operation Decoded v1.1 translation patch applied are detected automatically and installed directly without re-applying a disc patch.

Once installed, launch `./out/bin/ReDigitizeNative`.

## Enhancements & Environment Flags

| Feature | Default | Environment Override |
|---|---|---|
| 16:10 / widescreen aspect fill | Enabled (`REDIGITIZE_ASPECT=fill` uses renderer-side fill) | `REDIGITIZE_NO_ASPECT_FILL=1` |
| 2D UI + 3D frame interpolation | Enabled | `REDIGITIZE_INTERPOLATION_NO_THROUGH=1` |
| Right-stick & mouse camera | Enabled | `REDIGITIZE_NO_ANALOG_CAMERA=1` |
| Trigger profile (`unassigned` frees LT/RT) | Configurable | `REDIGITIZE_PAD_TRIGGERS=unassigned` |
| Battle AI reduced hesitation/wait | Enabled | `REDIGITIZE_NO_SMART_AI=1` |
| Stage-scaled Digimon lifespan (4x Rookie, 2x Champion, 1.33x Ultimate, 1x Mega) | Enabled | `REDIGITIZE_NO_STAGE_LIFESPAN=1` / `REDIGITIZE_NO_DOUBLE_LIFESPAN=1` |
| 3x faster dialogue text speed | Enabled | `REDIGITIZE_NO_FAST_TEXT=1` |
| Gradual analog walk/run + X sprint | Enabled | `REDIGITIZE_NO_ANALOG_RUN=1` |
| Multi-language string store | `en,ja` fallback | `REDIGITIZE_LANG`, `REDIGITIZE_STRINGS_DIR` |
| Debug socket & MCP server | Disabled | `REDIGITIZE_DEBUG_SOCKET=<path>` |

## Documentation & Credits

- [docs/MISSING.md](docs/MISSING.md) — HLE surface notes and remaining stubs
- [CREDITS.md](CREDITS.md) — Framework, translation, format documentation, and reference projects
