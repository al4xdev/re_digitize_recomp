# What is missing

What this port does not have yet, most blocking first. Everything here was measured by running the game or reading its own import table and code; where something was not measured it says so.

Platform for the runs below: Linux x86-64, Vulkan, PortableKit `mgs` branch at `e10a3db`, the recompiled corpus linked (`PSPRECOMP_NO_AOT=1` gives the interpreter on the same binary), no audio output in the scripted runs. All HLE this game needs and PortableKit lacks lives in `hle/redigitize/`, an HLE extension module; the `portablekit/` submodule is untouched.

## Where the port is

**The game boots, gets through its start-up screens, plays the opening movie and the first battle.** Ordered, as traced (scripted runs) and as played by hand:

1. `module_start` calls `sceKernelSetCompiledSdkVersion606` (argument `0x06060010`), creates five threads, reads `ARCVINFO.BIN` whole and about 18 pieces of `ARCV0.BIN`.
2. It tries to open `ms0:PSP/SAVEDATA/NPJH50588INS/0000026F.BIN` (not installed: error, and the game carries on).
3. It draws a "checking save data" bar and calls `sceUtilitySavedata` mode 15 (READDATASECURE) for `SaveData00` to `SaveData09`, one every 500 ms of game time, `DATA.BIN` each, with a 0x4410-byte buffer. Every one is answered "no such save" (`0x80110327`), which the game has its own handler for.
4. It shows a message that no save was found, then a yes/no question whether to start without a save. **The cursor starts on "no", and "no" restarts the scan**; "yes" goes on.
5. After "yes" it reads five more pieces of `ARCV0.BIN`, then the title: logo, "PUSH ANY BUTTON", then a menu (はじめから, つづきから, ネットワーク, データインストール).
6. はじめから loads `psmf.prx` and `libpsmfplayer.prx` (both as HLE stock modules) and plays `movie/opening.pmf` (480x272, 4 min 42 s, H.264 + ATRAC3+). Video decodes and shows correctly in the scripted captures (credit cards, the title card, the anime). Then the first scene and, by hand, the first battle.

By hand (reported by the owner, O0 build, window, sound on):

- The first battle is correct: animations and enemy behaviour.
- **The ground is missing near the camera in the field scenes.** In a city alley the floor is solid black everywhere near the camera and so are big wall panels (windows, signs and doors float where the wall behind them is gone); at the far end of the alley the floor is drawn. In a scene with a bridge the floor under and around it is black. The black sky in the bridge scene is correct. See section 9.
- **The opening movie has video and, apparently, no sound.** Measured in section 10: the sound is decoded and reaches the mixer; the first 22 s of the movie are silent by content.

## 1. Speed: the recompiled corpus

What it took, on this machine (12 cores, 31 GB, GCC 16.2, no ccache):

| Step | Wall time | Notes |
| --- | --- | --- |
| `scripts/generate.sh` (analyse + recompile) | 4 min 34 s | 204 units, 121 MB of C++, 12,304 function seeds, 707,417 emitted instructions, 832,791 registered blocks, 222 import wrappers |
| Compile, `PSPRECOMP_GENERATED_OPT_LEVEL=0`, `cmake --build out -j2` | 5 min 53 s | 205 generated units plus the host; 11 min of CPU |
| Compile, `PSPRECOMP_GENERATED_OPT_LEVEL=2`, `cmake --build out -j2` | 33 min 36 s | 66 min of CPU. `-j10` is the better setting here (12 cores, 31 GB): a full `-O0` build of the generated code and the host with `-j10` and ccache takes a few minutes |

The pool allowed 15 concurrent generated compiles (31 GB / 2 GiB); `-j2` held it to two. ccache (`/usr/bin/ccache`, picked up on the next configure as `Compiling through /usr/bin/ccache`) was installed after these builds.

Unsupported sites in the generated code: **73, all of one instruction, `break` (SPECIAL funct `0x0D`)** and nothing else. 72 are `break 7` (word `0x000001CD`) and one is `break 0` (`0x0000000D`, at `0x089E5184`). The 72 are the divide-by-zero check GCC puts after a `div`/`divu` (`beqzl divisor, next` with the `break 7` in the branch-likely delay slot, which runs only when the divisor is zero); the one is the instruction after a call that does not return (`jal 0x08B30FDC`). Neither is reached in normal play: in all the runs below no `unsupported` stop and no interpreter fallback happened. `PSPRECOMP_NO_INTERPRETER=1` ran 170 s of wall time (the whole scripted path, to the question and past it) without stopping: **the recompiler missed no address in that path.** The 204 other `unsupported(ctx.pc, 0u, "invalid internal function entry")` lines are each unit's dispatch guard, not instruction sites.

Same binary, same scripted path (`REDIGITIZE_PAD_SCRIPT`, headless, no renderer, `REDIGITIZE_PERF=log`; `PSPRECOMP_NO_AOT=1` for the interpreter):

| | Interpreter | Recompiled, `-O0` | Recompiled, `-O2` |
| --- | --- | --- | --- |
| Registered functions | 226 | 832,795 | 832,795 |
| Game steady state after "yes" (game 20 fps) | 18 to 19 fps, 94% of real time | 64 fps, 320% | 770 fps, about 3,850% |
| Scan and message phase | 50 to 56 fps, 250 to 280% | 130 fps, 650% | 1,230 fps, 6,140% |
| 4,000,000 dispatches | not reached in 170 s | 49 s wall, 192 s of game time | 5 s wall, 192 s of game time |
| I/O, save-data and pad-script sequence | | identical, line for line (65 lines) | identical to the `-O0` run (65 lines, no `unsupported` and no fallback) |

So the recompiled code at `-O0` is 3.4 times the interpreter in the busy phase, and at `-O2` about 10 times `-O0` (the same 4,000,000 dispatches in 5 s instead of 49 s). The `-O2` perf lines are only four one-second samples, since the run is over so soon; the wall time is the better figure. With the window and the renderer, a run is held to real time by the game's own 20 fps (`speed 100%`, `wait` about 40 ms of every 50): the game now has time to spare in these screens.

**PortableKit#20 (the recompiled build executing one display list per run, as in Tenkawa's notes) does not hit this game.** The recompiled build runs one list per game frame (`lists 64/s` headless, `lists 20/s` with the window), and the window shows every screen above, including a full-motion movie. Reported lists/s match the frame rate in every run.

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
| `scePsmfPlayer 0x58B83577` | `scePsmfPlayerSetPsmfCB` | the built-in `scePsmfPlayerSetPsmf` (`0x3D6D25A9`), same arguments | NID matches the name; PortableKit's table lacks the row, so its `try_add` of the name never bound it. `hle/redigitize/psmf_player.cpp` calls the built-in through `Runtime::invoke_import`. The game opens `movie/opening.pmf` with it |

The three power calls the game makes run every frame (4106 each in a 4106-frame run): it polls AC and battery state continuously, so a laptop-like "battery low" answer would be visible to it.

## 5. Still unimplemented imports

`HLE imports: 222 total, 557 implemented, 3 logging stubs` after the fill-ins above; none of the three has been called in any run:

| Library | Missing | Notes |
| --- | --- | --- |
| `sceNetAdhocctl` | `sceNetAdhocctlGetParameter` (`0xDED9D28E`), `sceNetAdhocctlGetPeerInfo` | Ad hoc play; the game imports the library but is not near it |
| `scePsmfPlayer` | `scePsmfPlayerGetCurrentPts` (`0x3ED62233`) | Imported; no call site was found in the recompiled code (its stub is only reached by fall-through), and its output layout is not known well enough to guess, so it stays a stub |

A profile `config/nids.csv` is supported by the framework to give the NID table rows like the one above without code, but it breaks the build today: the command that embeds it is not quoted (`/bin/sh: ... config/nids.csv: Permission denied`). `patches/portablekit/0001-quote-profile-nid-table-argument.patch` adds the missing `VERBATIM`; it is not applied to the submodule, and the extension's own fill-in does the job meanwhile.

## 6. The sound thread is not a stuck loop

Phase 1 reported `CsdThread` looping at `0x089F3B78`. That address is the instruction after a call to `__sceSasGetEndFlag`'s import stub (the thread is the one that happened to be running when the dispatch limit hit). The call counts say what it does: in a 4000000-dispatch run, 554,834 `__sceSasGetEndFlag` calls against 17,339 `__sceSasCore` calls is 32.0 per sound frame, one per SAS voice. It is the sound engine's normal polling, not a spin waiting for a flag that never changes.

## 7. What the GE ignores

Over about 5000 frames the GE reported **60 distinct ignored commands**, every one with value zero: the same commands as in earlier runs, a fixed preamble each frame (`0x20`, `0xc0` and `0xc8` thousands of times) and a long tail of once-only clears. Nothing here has been shown to affect what is drawn: the two screens captured are drawn correctly. It is a starting point for when something draws wrongly.

## 8. Test aids that are part of this module

- `REDIGITIZE_PAD_SCRIPT` (`hle/redigitize/pad_script.cpp`): scripted buttons in a headless run, `"READ:buttons[:hold];..."` counting `sceCtrlReadBufferPositive` calls (one per frame here). The window's own input script needs the renderer, and with no renderer there is no pad at all. The overlay is written after PortableKit's handler has returned its result and before the guest runs again, which bends the "pass it on as your last act" rule of chained overrides on purpose; it is off unless the variable is set.
- `REDIGITIZE_PREINSTALL=1`: runs the install copy at start-up.
- Scripted runs that reach a rendered scene: a small window, `video.unthrottled=1` in `settings.ini`, `REDIGITIZE_SCREENSHOT_DIR` (a BMP every 60 frames), and a pad script that holds up and circle through the menus to the first field scene (about frame 7,200 of an unthrottled run). A gamepad connected to the machine changes how the movie is skipped (a keyboard-only run skipped it, a run with the pad connected did not); not resolved.
- `REDIGITIZE_TRACE_SAVEDATA=1`: also prints each data-mode request's caller address and block sizes, and dumps the install request.

## 9. The ground is missing in the field scenes (open)

What the owner sees, by hand (O0 and O2 builds alike; the O2 build does not change it): in the field scenes of the city alley, the bridge scene and a sunset map, the ground near the camera is the clear colour, black, with **long straight edges** across the screen. A dirt-path decal that sits on the ground does draw, down to the bottom of the screen, with a jagged edge where its own alpha fades. Further away the ground is drawn: in the forest battle map it is correct everywhere. In the sunset map the teal plane beyond the black area is probably water, translucent on purpose, so "opacity grows with distance" is not established. The black sky is correct. Separate bugs seen in the same recordings and not investigated here: characters flicker to a solid black silhouette for single frames (in battle too), and no dynamic character shadow is drawn anywhere (the shadows baked into the scenery are fine).

**What the first 3D scene's frame is made of** (`REDIGITIZE_DUMP_FRAME=7260` on the scripted route to the first field scene, `REDIGITIZE_PAD_SCRIPT` as in section 8; the extra clip-space lines come from `patches/portablekit/0002-trace-draw-clip-space.patch`, which is not applied to the submodule):

- 55 transformed draws and 3 clears, vertex types `0x11e` (16-bit texcoords, 8888 colour, 16-bit position, no normals) for all but the last few, CLUT8 textures, depth test and write on with GEQUAL, culling on for most, alpha test (GEQUAL, reference 224) on the foliage and fence draws.
- Lighting is on for every one of them, with **all four lights off** and the global ambient `ffffff`, material update 3 (ambient and diffuse from the vertex colour): the lit result is the vertex colour times white, so lighting does not darken them. Draws without a colour carry their material colour instead.
- **Only 15 of the 55 draws have every vertex in front of the camera. 27 straddle the camera plane (some of their vertices have `w <= 0` after world * view * projection) and 13 are entirely behind it.** 15 have vertices whose normalised depth leaves -1..1 (down to -46). The straddling ones are the large ground and wall meshes (for instance 3,084, 2,154, 2,352, 2,730 and 7,446 vertices, 1,164 of them behind the camera in the 2,154 one).
- The viewport maps normalised depth to `30000 - 20000 z` (range 10000..50000) with GEQUAL, i.e. a reversed depth buffer, as PSP games use.

**What was excluded:**

- Stale or late texture data: a run with `REDIGITIZE_SYNC_TEXTURE_DECODE=1 REDIGITIZE_SYNC_UPLOADS=1` gives the same frames.
- A black or all-transparent ground texture: `REDIGITIZE_TEXTURE_DUMP` of the scene holds no such texture (two protagonist textures are alpha zero by design).
- Lighting turning the ground black: with no lights on and white ambient, the lit colour is the vertex colour (see above). A run with `REDIGITIZE_NO_LIGHTING=1` was planned and not done (see below).
- Drawing order and depth: not tested.

**What the evidence points at, not proven:** the missing parts end in straight lines, which says whole triangles (or halves of them) are missing, and the draws that make up the ground are among those with vertices behind the camera. The renderer does no clipping of its own (the vertex shader remaps `z` to Vulkan's `[0, w]` and leaves the rest to the GPU; nothing in `vulkan_renderer.cpp` tests `w`). The Dissidia notes (`.friends`, PPSSPP's software renderer) describe the console's side: with clipping off, a primitive with a vertex whose depth leaves the range or whose `w` is not positive is dropped whole, and a guard band drops more. Here the clip-enable register (`0x1C`) is on, which clips against the near plane instead. Which of the two the real console does to these triangles, and what Vulkan does with a triangle that has one vertex behind the camera and others 8 or 46 units beyond the depth range, is what the test below measures; the answer is not guessed here.

**The next experiment, which could not be run:** the rendered runs for this section stopped when the machine's NVIDIA driver and its user-space library went out of step (`nvidia-smi`: "Driver/library version mismatch", 620.73; the renderer then reports "no Vulkan device found" and runs headless), which a reboot or module reload fixes and a session cannot. With the GPU back:

1. `REDIGITIZE_ONLY_DRAWS=a-b` over the 55 draws, in bisection, with `REDIGITIZE_SCREENSHOT_DIR` at the frame of the scripted route: the half that contains the black area's ground is the one to look at. `REDIGITIZE_SKIP_DRAWS=a-b` does the opposite (does something drawn later cover it?).
2. `REDIGITIZE_NO_LIGHTING=1` on the same frame, to settle lighting for good.
3. If a draw that straddles the camera plane is the ground, render it in the scratch build with the vertices clipped on the CPU against `w > 0` (and the near plane) before submission, and see whether the ground appears: that decides between "the GPU's clip loses the triangle" (and the fix is a patch to the renderer in `patches/portablekit/`) and "the game never intended this triangle visible" (and the fix is in what the GE does with it).
4. `REDIGITIZE_SCREENSHOT_AFTER=N` (24 consecutive frames from N) catches the one-frame black silhouettes; `REDIGITIZE_INPUT_LIVE=<file>` takes steps appended while the game runs.

## 10. The opening movie's sound

Measured with `REDIGITIZE_TRACE_AUDIO=1`/`REDIGITIZE_TRACE_MPEG=1` over one full scripted run of the movie (338 s, `REDIGITIZE_NO_AUDIO=1` so the mixer runs and nothing is played): the movie's ATRAC3+ is decoded (channel 2 of the mixer, 43 to 44 `sceAudioOutput` calls per second of 1,024-sample blocks at full volume) and reaches the mixer output with peaks of 28,000 to 32,768 and an RMS of 1,300 to 6,500. The mixer output is **silent for the first 25 seconds of the run, which is the credit cards and title card that have no sound in them**, and non-silent from then on; no frame was dropped and none was flagged silent while the movie played. So nothing found says the sound is lost between the decoder and the mixer; the owner's "no sound" was heard before the audible part began, or comes from the output device, which no scripted run can check. If it persists on a longer watch by hand, `REDIGITIZE_TRACE_AUDIO=1` with sound on will say whether the mixer output stays loud while the device stays quiet.

## 11. Frame pacing and interpolation

The perf line's "interpolation 30 of 60" (and "interpolation 165" in the owner's O2 session) is PortableKit's frame interpolation: the renderer presents extra frames between the game's own frames, blending the draw transforms of the older frame toward the newer one. It is the video setting "Frame rate", and the framework builds it on `GameProfile::frame_vblanks`, the length of the game's own frame in vblanks (default 2, for a game that makes 30 frames a second).

This game's frame is 3 vblanks: `game 20.0` in the perf line at 100% speed, in the menus, the movie and the field alike (the owner's O2 play: speed 100%, a steady 20.0). The profile (`host/redigitize_profile.cpp`) now says `frame_vblanks = 3`. Not yet compared before and after in a rendered run (the GPU problem of section 9 came first): what to read is the `interpolation` figure and `fps` of the perf line, and the pacing in `REDIGITIZE_PERF=log`; with 2 the presented frames between two game frames are computed for a frame 33 ms long, with 3 for 50 ms.

Noted, not changed:

- `interpolation_thresholds` is the default, which was measured on Monster Hunter Portable 3rd's world scale (`docs/PROFILE_GUIDE.md`); this game's units are not measured. To be measured on the field scenes (camera cuts against motion).
- The owner reports interpolation at 165 Hz looks real and "Show frames early" improves input. The 2D interface still moves at 20 per second, expected while 2D draws are not interpolated.

## Next, in order

1. Restore the GPU (reboot: driver and library mismatch), then bisect the ground draw as in section 9 with the `0002` diagnostics applied in a scratch copy of the framework, and decide between the clipping and the other candidates before writing any fix.
2. Compare a rendered run before and after `frame_vblanks = 3` (section 11), then measure interpolation thresholds for the field scenes.
3. Let the game save and take it past the first field scenes: that calls the save write-side modes (section 3) and shows the install request's parameter block (section 2). A PGD keys file (`kirk.aes.38`, `.39`, `.63`, `amctrl.1CD4`, `.1CE4`, `.1CF4`) makes the installed data readable.
