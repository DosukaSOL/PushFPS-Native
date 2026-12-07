# Engineering baseline

The state of PushFPS Native before the stability programme of December 2026, and how each finding of
the code audit that started it stands. Written first, changed only to add what later work settled.

## Snapshot

| | |
|---|---|
| Audited commit | `efbedbb03e41d7af0c95c173fac5824ec4204a5a` (`main` and `dev` alike on 6 December 2026) |
| Release | v1.1.0, published 6 December 2026, signed (key fingerprint `01a5c79c632e7296`) |
| Tracked files | 241 |
| Open issues and pull requests | none |
| Branches | `main`, `dev`, `screenshots` (pictures from the build), `video/fetch` (a scratch branch, safe to delete) |

Release files of v1.1.0 (SHA-256, from its signed `SHA256SUMS.txt`):

| File | SHA-256 |
|---|---|
| `PushFPS-Native-1.1.0-win64.zip` | `231fbde16ea066fb8eaf1685fae68fe5fc041e0c85cf0cf12f358faf426e21de` |
| `PushFPS-Native.exe` | `0ff6edd09bcbb521ef67729bf98e6e5c4aa46023ff20964e148a92ef3147f4bd` |
| `pushfps-native-dxgi.dll` (64-bit) | `c730fc9f4701c0918b3a2b90c984729c0d12ac0e54607a501ecf608a827e7a15` |
| `pushfps-native-x86.dll` (32-bit) | `44fb0825914926c11ee7a9172e644fb9fd8ec65c3086aa18b907ee876dbd2ca0` |

## What was run, and where

Nothing in this baseline ran on a real graphics card or in a real game. That is the evidence boundary
for every row of `FEATURE_PARITY_MATRIX.csv`.

| Check | Where it ran | Result at the baseline |
|---|---|---|
| Release build, 64-bit and 32-bit, MSVC, real `fxc` shaders | GitHub's `windows-2022` runner (run 47657143779) | built |
| Unit tests (frame generation and HDR references, settings, anti-cheat lists, pacing, Steam's files, update rules) | the same run, and locally with g++ under AddressSanitizer and UndefinedBehaviorSanitizer | all passed |
| Exports of the five libraries against the runner's own | the same run (`scripts/check_exports.py`, both architectures) | none missing |
| Frame generation through the DLL: Direct3D 11 and 12 at 2X, 3X, 4X, depth | the same run, on WARP (Windows' software renderer) | frames match the reference |
| Direct3D 8, 9, 9Ex, 10, OpenGL, Vulkan through the DLL | the same run: WARP; Vulkan on Mesa's lavapipe; OpenGL and Vulkan by the processor copy | frames match the reference |
| Recording, comparison clips, instant replay | the same run, WARP, Windows' software encoder, no sound device | files open and hold the scene |
| The app: install, keep another mod, remove, refuse; install itself; signature check | the same run | passed |
| Debug builds | not built | |
| MSVC `/analyze`, clang-tidy, Cppcheck, Application Verifier | not run | |
| Real graphics cards, real drivers, real games, HDR screens, sound in recordings | not run | |

Local checks without Windows: `scripts/local_check.sh` compiles and links both architectures with
llvm-mingw (shaders as stubs), and the pure tests build with g++. No Windows program can be run there.

Start-up of the DLL was read for objects whose construction runs code while Windows loads it (its loader
lock is held then): there is no namespace-scope object that loads a library, starts COM or starts a thread.

## The audit's findings

Status words: **CONFIRMED PATH** the code does what the finding says, read at the audited commit, with no
failure witnessed in a game; **REPRODUCED** shown to fail by a test; **FIXED** with the pull request that
did it; **INCONCLUSIVE** not settled.

| Finding | Status at the baseline | Where |
|---|---|---|
| P0-01 `DllMain` loads the real library and a kept mod under the loader lock | CONFIRMED PATH | `src/proxy/Proxy.cpp` `DllMain` → `loadReal()` → `LoadLibraryExW` twice |
| P0-01 one stub answers every missing function with `E_NOTIMPL` | CONFIRMED PATH: wrong for functions that return a pointer or nothing, and in 32-bit it leaves a stdcall caller's arguments on the stack | `pfn_missing_export` |
| P0-02 another mod's file is renamed before PushFPS Native's own file is known to be there and copied | CONFIRMED PATH: a failed copy leaves the mod under `<name>.chain.dll` with nothing under its own name | `launcher/Install.cpp` `install()` |
| P0-02 removal says "exactly as it was" without checking | CONFIRMED PATH | `remove()` |
| P0-03 a missing or unreadable `pushfps-native-target.txt` does not switch the DLL off | CONFIRMED PATH | `src/hooks/Hooks.cpp` `allowed()` |
| P0-03 no Steam record of a game counts as "fine" | CONFIRMED PATH (by design until now: a game that is not Steam's has no record) | `src/core/SteamInfo.h` `judge()` |
| P0-04 a keyed mutex not handed over in 2 s is logged and the texture is read anyway; `ReleaseSync` without having it | CONFIRMED PATH | `src/engine/Engine.cpp` `process()`, `releaseSlot()` |
| P0-05 the game's buffers are dropped before the new ones are known to exist | CONFIRMED PATH | `src/swapchain/SwapChainProxy.cpp` `resize()` |
| P0-06 no repair or restore without starting the game | CONFIRMED PATH (the app has Remove only) | `launcher/Main.cpp` |
| P1-01 a recording is reported saved when its file could not be moved | CONFIRMED PATH | `src/record/Recorder.cpp` `close()` |
| P1-02 two games whose programs share a name share settings and log | CONFIRMED PATH | `src/core/Paths.cpp` |
| P1-03 the files of the version before are deleted at the next start, healthy or not | CONFIRMED PATH | `launcher/Update.cpp` `cleanUpAfterUpdate()` |
| P1-04 `Present1` ignores its parameters; `ResizeBuffers1` ignores queues and node masks | CONFIRMED PATH | `SwapChainProxy.cpp` |
| Direct3D 10's keyed-mutex path has run on no machine | CONFIRMED (CI's software renderer has no keyed mutexes; it runs the processor-sync path) | `CLAUDE.md`, lessons |

Later sections of this file are added by the pull requests that change a status.

## What changed since the baseline

One row per finding that a pull request changed. "Evidence" is the build that ran its tests; everything
in it ran on GitHub's Windows machine with Windows' software renderer, never on a real graphics card or
in a real game.

"Release 1.2.0's build" in the rows below is run 47723372187 (the last build of the release's pull
request: every step passed) and the release build, 47728474194, that ran the same steps again on `main`
(1086 checks passed, none failed; the checksum list's signature verified with the app's key). The first
release build, 47727291678, failed one check and published nothing: with AI picture enhancement only the
made frames before the model starts have a true frame to compare with, there were four of them where
three builds had two, and their average gain over a blend was 4.96 dB against a pass mark of 5 that is
meant for a whole run. So few frames are held to a floor each now (`tests/integration/CheckFrames.cpp`,
`docs/PERFORMANCE_RESULTS.md`); nothing but that check, a made-up name in a test and documents differs
between the two builds.

| Finding | Status now | Pull request | Evidence | Not tested |
|---|---|---|---|---|
| P0-01 `DllMain` loads libraries under the loader lock | FIXED: `DllMain` loads nothing; the real library and a kept mod are loaded at the first call of any export, with no lock of PushFPS Native's held while Windows loads | #1 | Build 47676087052: `ProxyProbe` (all five libraries, the first call from 16 threads at once: 209 answers equal to System32's, on x64 and x86; 100 starts with none failing; nothing loaded before the first call), a kept mod calling back from its own `DllMain` | Application Verifier; a real game; real ReShade or Special K |
| P0-01 one answer for every missing function | FIXED: 24 exports answer in their own type and calling convention (`?hr`, `?zero`, `?fn` in `src/proxy/exports.txt`); any other missing function stops the program with a line in the log saying which | #1 | The same build: `ProxyProbe --missing` (the 32-bit stack measured after each call), `--stopped` | A Windows that really lacks one of these functions |
| P0-02 another mod's file is renamed before PushFPS Native's own is known to be there | FIXED: installing, updating and removing are one transaction each (`src/core/InstallTransaction.h`): the new file is written beside its place and checked by its SHA-256 before anything is renamed, every step is in a journal first, and a change that was cut off is finished or undone at the next start of the app or by `--repair` | #2 | Build 47682701655: `InstallTests` (every operation of every change broken once, then recovered: the folder is as before or as wanted, never in between), and on a real disk "Installing and removing, broken at every single step" (the app killed or made to fail at each step, in both orders) | A power cut on a real disk; antivirus that holds a file; network drives; a game folder under OneDrive |
| P0-02 removal says "exactly as it was" without checking | FIXED: removal puts a kept mod back only where its recorded SHA-256 says it is that file, deletes only what its hash says is PushFPS Native's own, and says what it found when the folder is not as recorded | #2 | The same build: `InstallTests`; the app's "installs, refuses and removes" step | Other mods that change their own file between install and removal |
| P0-03 a missing or unreadable note does not switch the DLL off | FIXED: the DLL works only where its app installed it: note and record must be there, readable and fit the library's name, the program, the folder and the DLL's own SHA-256 (`src/core/InstallIdentity.h`); anything else gets Windows' own behaviour | #4 | Build 47682774624: `EligibilityTests`; "PushFPS Native does nothing where it should not" (a copy put there by hand, another program in the folder, a renamed, moved and copied game, a changed file, a note that cannot be read) | Real launchers that start the game from another folder; games that update their own program while installed |
| P0-03 no Steam record counts as "fine" | FIXED: a game is verified, offline-only, unknown or blocked (`src/core/Eligibility.h`, the same code in the app and the DLL, asked at every start); unknown and offline-only need the player's word, written into the record; blocked has no way round | #4 | The same build: `EligibilityTests`, `SteamInfoTests`; "Steam's record of a game" (a record that later turns to VAC, breaks or goes away) | A real Steam client's files beyond the build's own writer of the formats; Epic, GOG and other stores (their games are "unknown") |
| P0-04 a texture is read without its keyed mutex; `ReleaseSync` without having it | FIXED: who owns a shared texture is explicit (`src/core/SlotOwnership.h`); the presenter reads only what it owns and only after `AcquireSync` answered `S_OK`; a key goes back once and only when it was given; a failed hand-over sets the texture aside | #5 | Build 47685005905: `OwnershipTests` (every step from every state, 1.6 million random steps against a pretend keyed mutex), "Faults in the hand-over of frames" (25 runs: the copy that never finishes, the key not handed over, a reading that never ends, the device gone, an exception in the presenter and a second one; no run waits for ever, no step is refused) | The keyed-mutex path on a card that has keyed mutexes (the build's renderer has none); a device really lost; a real driver's faults; runs of hours |
| P0-04 (found on the way) a game waiting for its latency object could wait for a frame that was never handed over | FIXED: every present that hands no frame over lets the game through (`Engine::notHanded`) | #5 | The same build: the fault runs with `--waitable` | A real game that paces itself by the waitable object |
| New: AI picture enhancement (PushFPS's feature, in the game) | ADDED, off unless switched on: NVIDIA's model over every frame, from the files an installed PushFPS and the graphics driver have; nothing of NVIDIA's shipped or downloaded (`docs/AI_PICTURE_ENHANCEMENT.md`) | #6 | Build 47689464258: `EnhanceTests`; the pictures against the reference pixel by pixel (within one step of 255) with a stand-in for the model that keeps the real file's strictness; frames made between enhanced pictures (73.5 dB against the reference, 53 and 57 pairs); nine ways of going wrong, each ending the feature and not the game | NVIDIA's real model on a real card: nothing of it has run through this code. The signature check; a game with administrator rights; a game that uses NGX itself; what it costs |
| P0-05 a resize that fails half-way leaves frame textures of one size beside game buffers of another | FIXED: a resize is all or nothing (`docs/ENGINE_DESIGN.md`); where putting back cannot be, the engine is unusable and the game is told. `Present1`'s dirty rectangles and `ResizeBuffers1`'s nodes are honoured or refused | merged | release 1.2.0's build | no real game resized through a failure |
| P0-06 no way out of a game that does not start without starting it | FIXED: Switch off, Repair and Remove in the app and on the command line; none starts the game | merged | release 1.2.0's build | |
| P1-01 "saved" was said of a recording that had not been checked | FIXED: saved only when the file is there and opens; nothing recorded is deleted before something as good opens (`src/record/RecordFinish.h`) | merged | release 1.2.0's build | no graphics card's encoder |
| P1-02 two games with the same file name shared settings and log | FIXED: a game is its program's true path (`src/core/GameProfile.h`) | 10 | release 1.2.0's build | |
| P1-03 an update that did not start left no way back | FIXED: an update is a transaction with a journal and the version before kept; a version that does not start twice is given up (`src/core/UpdateTransaction.h`) | 17 | release 1.2.0's build | a whole update from GitHub |
| P1-04/05 swapchain calls answered by guess | FIXED: every call of IDXGISwapChain to 4 is written down with who answers it, and held against Windows' own answers line by line (`docs/DXGI_CONTRACT.md`); the first comparison found seven answers that differed, now Windows' | 18, 23 | release 1.2.0's build | a real card; exclusive full screen |
| P1-06 recording under a long session: a frame lost when a file began, a drive that ran full | FIXED: encoders open on their own thread and a file begins with the frame the one before ended with; a recording stops and is saved before the drive is full | 16, 20 | release 1.2.0's build | a session of hours has not been recorded |
| P1-07 quality measured as an average only | ADDED: the worst place of a frame, structural similarity and the worst tenth of the frames, printed by every run (`src/fg/Quality.h`); no pass mark hangs on them yet | 23 | release 1.2.0's build | measured on a drawn scene only |
| P1-08 compatibility claimed from what compiles | WRITTEN DOWN: `docs/COMPATIBILITY_MATRIX.md` says what ran where: the build machine in detail, six graphics cards on the owner's word of 7 December 2026 (RTX 5090, 5070, 4080, 4070, 2080; RX 9070 XT), one session with notes | this release | | every row marked "no report" |
| P1-09 diagnostics a person can send without their name | ADDED: *Write a report* (`src/core/Report.h`); logs never hold the user's name | 21 | release 1.2.0's build | |
| P1-10 what PushFPS's Native mode relies on was not written down | WRITTEN DOWN and held by tests (`docs/FAMILY_CONTRACT.md`) | 19 | release 1.2.0's build | not run with a real PushFPS beside it |
| P2-01/09 finding games; P2-02/06 profiles and optimiser; P2-09 presets; P2-10 the interface | ADDED: the app finds games from the stores' records (only games), *Optimise this game* from a measured session, *Share these settings*, the menu and the app as cards that fold | 11, 13, 14, 15, 22 | release 1.2.0's build | none of it on a real PC since it was built |
| P2-03, P2-04, P2-05, P2-07, P2-08, P2-11, P3 | NOT BUILT: each with what it waits for in `docs/ROADMAP.md` | | | |

## The contract other programs rely on

`"PushFPS Native.exe" --check <game.exe> --json` prints one line, schema 1, which PushFPS's Native mode
reads. Its keys are never renamed or removed, only added to: `schema`, `code`, `readable`, `x64`, `arch`,
`installAs`, `oursElsewhere`, `graphics`, `likelySupported`, `antiCheat`, `antiCheatWhere`, `bySteam`, `dxgi`,
`version`, `chain`, `blocker32`, `steamGame`, `steamAppId`, `steamInfoRead`, `steamName`, `onlineToo`,
`onlineReason`. Exit codes: 0 fine, 1 failed, 2 usage, 3 blocked (anti-cheat or Steam's record), 4 not an
x64 or x86 program, 5 the folder needs administrator rights, 6 another mod's file is there, 7 a program of
the other architecture beside it loads the same library, 8 online play too (needs `--offline`).

Since the baseline (all added; nothing above changed its name or its meaning): `revision` (2), `record`
(`none`, `ok`, `missing`, `stale`), `target`, `interrupted`, `needsRepair`, `folderProblem`, `plan` (what
Install would change, in words), `class` (`verified`, `offline-only`, `unknown`, `blocked`), `classReason`,
`needs` (`""`, `offline`, `single-player`), `playsOffline`, `singlePlayer`, `store`. New exit codes: 9 the game
is running, 10 a folder PushFPS Native does not write to, 11 an interrupted change could not be finished or
undone yet, 12 another copy of the app is at work in that folder, 13 a game nobody could check (needs
`--confirm-single-player`). New commands: `--repair <game.exe>`; new option: `--confirm-single-player`.
What changes for a program that drives the app: `--check` now answers 13 (it answered 0) for a game that
is not Steam's or whose Steam record cannot be read, and `--install` refuses such a game without the new
option; 10 for a program that is not there or in a refused place. A program that treats every code but 0
as "not fit" stays right. `docs/ELIGIBILITY.md` says what the classes are.

Files beside a game at the baseline: PushFPS Native's DLL under one of `dxgi.dll`, `d3d9.dll`, `d3d8.dll`,
`opengl32.dll`, `vulkan-1.dll`; `pushfps-native-target.txt`; a kept mod as `<name>.chain.dll`. Since:
`pushfps-native-install.ini` as well (`docs/SECURITY_AND_INSTALL_RECOVERY.md`).
Per-user data: `%LOCALAPPDATA%\PushFPS Native` (`app.ini`, `games\<exe>.ini`, `logs\<exe>.log`, `replay\`,
`update.ini`).

## Third-party code

`THIRD_PARTY_NOTICES.md` lists it: Dear ImGui 1.92.9b (MIT), MinHook 1.3 series (BSD 2-clause), d3d8to9
at commit 3017d01 (BSD 2-clause), Vulkan-Headers 1.4.370 (Apache 2.0 or MIT, headers only). All are
compatible with the GPL 3.0 and ship their licence texts. Nothing is downloaded at build time except, in
CI only, the Vulkan loader's source and Mesa's software Vulkan for the test of Vulkan games (neither is
shipped).
