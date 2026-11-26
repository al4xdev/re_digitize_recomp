# What is missing

What this port does not have yet, most blocking first. Everything here was measured by running the game or reading its own import table and code; where something was not measured it says so.

Platform for the runs below: Linux x86-64, Vulkan, PortableKit `mgs` branch at `e10a3db`, interpreter only (no recompiled code), no audio output. All HLE this game needs and PortableKit lacks lives in `hle/redigitize/`, an HLE extension module; the `portablekit/` submodule is untouched.

## Where the port is

**The game boots, scans its save slots and starts playing sound.** Ordered, as traced:

1. `module_start` calls `sceKernelSetCompiledSdkVersion606` (argument `0x06060010`), creates five threads, reads `ARCVINFO.BIN` whole and about 18 pieces of `ARCV0.BIN`.
2. It tries to open `ms0:PSP/SAVEDATA/NPJH50588INS/0000026F.BIN` (not installed: error, and the game carries on).
3. It draws a "checking save data" bar and calls `sceUtilitySavedata` mode 15 (READDATASECURE) for `SaveData00` to `SaveData09`, one every 500 ms of game time, `DATA.BIN` each, with a 0x4410-byte buffer. Every one is answered "no such save" (`0x80110327`), which the game has its own handler for.
4. It shows a message that no save was found, then a yes/no question whether to start without a save. **The cursor starts on "no", and "no" restarts the scan**; "yes" goes on. (This cost two runs: a confirm press at the default answer looks like a hang.)
5. After "yes" it reads five more pieces of `ARCV0.BIN` (offsets around 417 MB and 7.8 MB), then runs ATRAC3+ decoding (399 `sceAtracDecodeData` calls in the bounded run) and draws about 4100 frames. That is as far as any run got.

With a window (`window_scale=1`, `present_mode=immediate`) the rendered run reached frame 2200 in 120 s and drew the message bar and the yes/no question correctly. A first rendered run at the default window size managed about 130 frames in the same time, so use a small window for anything that needs a picture.

## 1. Speed: no recompiled code

The build reports no AOT units for the game: the recompiled corpus has not been built. Everything runs in the interpreter, about 3 million guest instructions per second of wall time in headless runs, and the game wants far more. Game time passes about as fast as real time only because the game spends most of it waiting; any load is slow. The profile's recompile step has not been run, and it is the thing to do before any further HLE can be judged by playing.

## 2. Installed data needs the player's PGD keys

`sceUtilityGamedataInstall*` is implemented (`hle/redigitize/gamedata_install.cpp`): it copies every file of `PSP_GAME/INSDIR` to `ms0:PSP/SAVEDATA/NPJH50588INS/` as it is on the disc, on a worker thread, skipping files already there with the right size. Measured with `REDIGITIZE_PREINSTALL=1` (the same copy, at start-up): 998 files, 328 MiB, under a second from a warm disc cache, and the game's open of `0000026F.BIN` then succeeds.

What the game does next is `sceIoIoctl(fd, 0x04100001, key, 16)`, which PortableKit answers by decrypting the PGD container, and that needs the keys file: `[pgd] ...: cannot decrypt: the keys file has no kirk.aes.38`. The game gets the I/O error back and carries on exactly as without the install (same reads, same screens, see the run comparison below). So the install is harmless without keys and useless without them. It also means the missing-install path is a working path: the game reads the disc archive instead.

Not established:

- **The layout of the install request's parameter block.** No run has reached `sceUtilityGamedataInstallInitStart`: the game offers the install from somewhere past the point any run got to. The destination folder is therefore the disc id plus `INS`, which is the folder the game opens, instead of a name read from the block. `REDIGITIZE_TRACE_SAVEDATA=1` dumps the first 0x100 bytes of the block at the call so the layout can be read off then.
- The result code left in the block when the copy fails (`0x80110301`, a guess) and the status sequence the game expects while the copy runs (it follows the other dialogs: 1, 2 while copying, 3, then shutdown).
- That a decrypted read of an installed file gives what the disc archive gives. Needs the keys.

## 3. Save data

Implemented in `hle/redigitize/savedata_secure.cpp`: the "data" family, modes 13 to 21, which PortableKit answers with a parameter error. They sit on PortableKit's own save store, so a save is a PSP-layout folder (`PARAM.SFO` and the data file), encrypted with the game key when the program has the console's save keys and plain when it does not.

| Mode | Behaviour | Status |
| --- | --- | --- |
| 15 READDATASECURE, 16 READDATA | Read `fileName` into `dataBuf`, set `dataSize`. No folder: `0x80110327`. Folder but no file: `0x80110329`. Damaged: `0x80110326` | 15 measured (ten calls, all "no folder"); the data path is untested because no save exists yet |
| 13/14 MAKEDATA(SECURE) | Create the folder and write `dataBuf` | not called yet |
| 17/18 WRITEDATA(SECURE) | Replace the file in an existing folder; no folder: `0x80110327` | not called yet |
| 19/20 ERASE(SECURE), 21 DELETEDATA | Remove the named file | not called yet; 21 is treated like the others without evidence |

The result codes are the console's `RW` family (`0x80110321`..`0x8011032A`); three independent public implementations agree on them, and the game's own result switch (read from its code) has a branch for each of `0x321`..`0x32A` except `0x328`, `0x327` among them.

What to do next: let the game save. That calls the write-side modes, which will show whether MAKEDATA or WRITEDATA is the first and what the block holds.

## 4. Fill-ins and what was checked

NIDs are the first four bytes of the SHA-1 of the function name, read little-endian; every one below was recomputed to match, except the SDK-version call, whose NIDs do not follow that rule.

| NID | Function | Answer | Evidence |
| --- | --- | --- | --- |
| `SysMemUserForUser 0x358CA1BB` | `sceKernelSetCompiledSdkVersion606` | 0 | name from two public NID tables; the call is the first one of `module_start` with `a0 = 0x06060010` |
| `scePower 0x0AFD0D8B` | `scePowerIsBatteryExist` | 1 | NID matches; game code returns `(result == 1)` |
| `scePower 0x87440F5E` | `scePowerIsPowerOnline` | 1 | NID matches; same use |
| `scePower 0x2085D15D` | `scePowerGetBatteryLifePercent` | 100 | NID matches; the game takes 0..100 and anything else becomes -1 |
| `scePower 0x1E490401` | `scePowerIsBatteryCharging` | 0 | NID matches; not called in any run |
| `scePower 0xD3075926` | `scePowerIsLowBattery` | 0 | NID matches; not called in any run |
| `sceAtrac3plus 0xECA32A99` | `sceAtracIsSecondBufferNeeded` | 0 | NID matches; called once after the first streamed track is set up. PortableKit never needs a second buffer (see its `sceAtracGetSecondBufferInfo`), so this agrees |
| `sceAtrac3plus 0x83BF7AFD` | `sceAtracSetSecondBuffer` | `0x80630022` (not needed) | NID matches; not called in any run |

The three power calls the game makes run every frame (4106 each in a 4106-frame run): it polls AC and battery state continuously, so a laptop-like "battery low" answer would be visible to it.

## 5. Still unimplemented imports

`HLE imports: 222 total, 556 implemented, 4 logging stubs` after the fill-ins above; none of the four has been called in any run:

| Library | Missing | Notes |
| --- | --- | --- |
| `sceNetAdhocctl` | `sceNetAdhocctlGetParameter` (`0xDED9D28E`), `sceNetAdhocctlGetPeerInfo` | Ad hoc play; the game imports the library but is not near it |
| `scePsmfPlayer` | `scePsmfPlayerGetCurrentPts` (`0x3ED62233`), `scePsmfPlayerSetPsmfCB` (`0x58B83577`) | Movie playback; the game loads `psmf.prx` and `libpsmfplayer.prx` from the disc. Expect these at the first movie |

## 6. The sound thread is not a stuck loop

Phase 1 reported `CsdThread` looping at `0x089F3B78`. That address is the instruction after a call to `__sceSasGetEndFlag`'s import stub (the thread is the one that happened to be running when the dispatch limit hit). The call counts say what it does: in a 4000000-dispatch run, 554,834 `__sceSasGetEndFlag` calls against 17,339 `__sceSasCore` calls is 32.0 per sound frame, one per SAS voice. It is the sound engine's normal polling, not a spin waiting for a flag that never changes.

## 7. What the GE ignores

Over about 5000 frames the GE reported **60 distinct ignored commands**, every one with value zero: the same commands as in earlier runs, a fixed preamble each frame (`0x20`, `0xc0` and `0xc8` thousands of times) and a long tail of once-only clears. Nothing here has been shown to affect what is drawn: the two screens captured are drawn correctly. It is a starting point for when something draws wrongly.

## 8. Test aids that are part of this module

- `REDIGITIZE_PAD_SCRIPT` (`hle/redigitize/pad_script.cpp`): scripted buttons in a headless run, `"READ:buttons[:hold];..."` counting `sceCtrlReadBufferPositive` calls (one per frame here). The window's own input script needs the renderer, and with no renderer there is no pad at all. The overlay is written after PortableKit's handler has returned its result and before the guest runs again, which bends the "pass it on as your last act" rule of chained overrides on purpose; it is off unless the variable is set.
- `REDIGITIZE_PREINSTALL=1`: runs the install copy at start-up.
- `REDIGITIZE_TRACE_SAVEDATA=1`: also prints each data-mode request's caller address and block sizes, and dumps the install request.

## Next, in order

1. Run the profile's recompile step and link the corpus: nothing past the opening can be judged at interpreter speed.
2. Get a keys file for PGD data (`kirk.aes.38`, `.39`, `.63`, `amctrl.1CD4`, `.1CE4`, `.1CF4`), or leave the install out and accept the slower disc path. With the keys, decrypted reads of an installed file can be compared with the archive.
3. Take the game on past "start without a save": a rendered run with a small window and the input script (confirm is circle; move up first), to find where it offers the install and what its parameter block holds.
