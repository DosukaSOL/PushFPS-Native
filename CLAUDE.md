# PushFPS Native — notes for Claude and other agents

PushFPS Native is the PC-game member of the PushFPS family (https://github.com/DosukaSOL/PushFPS):
one DLL placed beside a single-player game (as `dxgi.dll`, `d3d9.dll`, `d3d8.dll`, `opengl32.dll` or
`vulkan-1.dll`: Direct3D 8 to 12, OpenGL and Vulkan, 32-bit and 64-bit) that adds frame generation,
Native HDR, sharpening and a live in-game menu, plus an app that installs it. Owner: DosukaSOL. Repository:
https://github.com/DosukaSOL/PushFPS-Native. Website: https://dosukasol.github.io/PushFPS-Native/
(`website/`, published by `.github/workflows/pages.yml`).

## Rules

1. **Safety is the product's first feature.** The anti-cheat guard (`src/core/AntiCheat.h`, used by the
   DLL in `src/hooks/Hooks.cpp` `start()` and by the app in `launcher/Install.cpp`) is never weakened,
   bypassed or made optional, and the app never gets an override for it. Every user-facing text that
   explains installing says: single-player games without anti-cheat only, and why (anti-cheat cannot
   tell it from a cheat; accounts get banned). Add names to the lists when a game or anti-cheat is
   reported; never remove one without a reason written in the commit.
2. **No network code in the DLL, ever.** The app's only network use is its own update (the owner's
   decision, 6 December 2026): GitHub's API for this repository's latest release, and that release's own
   files, nothing else and nobody else's (`src/core/UpdateRules.h`, `launcher/Update.cpp`); installed only
   when `SHA256SUMS.txt` is signed with the key in `launcher/UpdateKey.h` (its private half only in the
   secret `UPDATE_SIGNING_KEY`, never in the repository or a log) and every file matches it. Never download
   a third-party component (the DLSS Swapper lesson: it fetched someone else's installer, which was
   compromised). No telemetry. Links open in the browser. Written outside `%LOCALAPPDATA%\PushFPS Native`:
   the one DLL beside a game when the user asks (under one of the five names, with its two notes
   `pushfps-native-target.txt` and `pushfps-native-install.ini`, and for the length of a change the journal
   and its own `.tmp` files) and a kept mod's rename to `<name>.chain.dll`; the installed app in
   `%LOCALAPPDATA%\Programs\PushFPS Native` (never PushFPS's folder; a copy inside PushFPS's folder never
   installs or updates itself), its Start menu shortcut and its entry under
   `HKCU\...\Uninstall\PushFPSNative`; recordings in Videos\PushFPS Native or the folder the user chose
   (the replay's pieces stay in `%LOCALAPPDATA%\PushFPS Native\replay`).
3. **Anything PushFPS Native cannot handle goes to Windows untouched.** `createSwapChainProxy` returns
   `S_FALSE` (the game gets a real swapchain) for any unusual request or failure; the Direct3D 9 front
   creates the device again exactly as asked, Direct3D 8 without an assembler gets the real `d3d8.dll`,
   Vulkan devices with presentation extensions are left alone. Never fail the game's call because of
   PushFPS Native.
4. **No vendor SDKs, models or marks in the repository or the package.** No NVIDIA/AMD/Intel code, header or
   file is committed, linked, shipped or downloaded. AI picture enhancement (the owner's decision, 6 December
   2026: PushFPS's feature of that name, in the game) runs NVIDIA's model from files that are already on the
   PC: the model's file an installed PushFPS has, and the graphics driver's own NGX core. What may be loaded
   into a game and how it is checked is in `docs/AI_PICTURE_ENHANCEMENT.md` and is never loosened: NVIDIA's
   file only with NVIDIA's signature, held open from the check until it is loaded; the unsigned
   cross-generation copy only from PushFPS's own folder and never into a game that runs with administrator
   rights; the build's stand-ins only in the build's own test games. Its name is "AI picture enhancement"
   everywhere, as in PushFPS (the owner: "Keep calling it ai picture enhancement"); what users read says the
   model is NVIDIA's and that PushFPS Native brings no copy of it. Marketing describes features, never "DLSS",
   "RTX HDR" or vendor logos as ours (a factual comparison in the FAQ is fine).
5. **Commits** are the owner's: `git -c user.name=DosukaSOL -c user.email=DosukaSOL@users.noreply.github.com`,
   never a private address. Work on `dev`; `main` gets what is released.
6. **Be honest about verification.** The CI runs everything on WARP (Windows' software renderer) and
   Vulkan on Mesa's lavapipe; say "on WARP" / "on lavapipe" for that, and never claim a real graphics card
   or a real game was tested unless one was (the cards it was tested on: the map's row "Tested graphics
   cards"). On WARP the OpenGL test runs the processor copy (no
   `WGL_NV_DX_interop2`); whether the Vulkan test took the shared path or the processor copy is in its log.

## Map

| What | Where |
|---|---|
| The proxy: every export of the five libraries; the file name it was loaded under picks the group, the real library comes from System32 (or `<name>.chain.dll`) | `src/proxy/exports.txt` (`*` ours, `@N` ordinal only) -> `scripts/gen_proxy.py` writes `ExportList.h`, `exports.def` and the MASM/GNU thunks for x64 and x86; `Proxy.cpp`; checked by `scripts/check_exports.py` |
| The fronts: each library's entry points | `src/front/` (`Dxgi.cpp`; `D3D9.cpp` through D3D9On12 + `Copier12`; `D3D8.cpp` through `third_party/d3d8to9`; `OpenGL.cpp` (WGL_NV_DX_interop2 + `Copier11`, else glReadPixels); `Vulkan.cpp` (fake swapchain, D3D11 texture/fence import, else a buffer copy); `Deliver.h` (fps limit, slot, copy, submit, Lower delay)) |
| Hooks (MinHook): swapchain creation, views and GetDesc of typeless back buffers, raw input while the menu is open | `src/hooks/Hooks.cpp` (`allowed()`, `decide()`, `startDxgi()`) |
| The game's depth (Direct3D 11 only) | choice `src/core/DepthChooser.h` (pure, tested in `CoreTests`), hooks `src/swapchain/DepthCapture.h` (vtable indices checked by `src/hooks/VtableCheck.c` at build time), copy into the engine's depth twins in `GameSide11.cpp`, `Engine::enableDepth` |
| The swapchain the game gets (IDXGISwapChain4) | `src/swapchain/SwapChainProxy.cpp`; the game's side (its back buffers and the copy into the shared texture) in `GameSide11.cpp` / `GameSide12.cpp` |
| The engine: own D3D11 device, own swapchain, three shared textures (with depth twins, keyed mutexes for D3D10, CPU uploads for GL/Vulkan), two shared fences, presenter thread; adaptive output clock `OutputClock` in `src/core/Pacing.h`; Even frame timing `PresentPhase` (same file, `tests/unit/CoreTests.cpp`; setting `EvenTiming`, off unless switched on, not in presets; acts only where frames wait for their moment: VRR pacing and adaptive): a pair is spread from its arrival plus the 95th percentile of the last second's readiness (up at once, down `kLower` a reading, kept with fewer than `kFew` readings), at most a quarter of the game's frame, and `wait()` so short that the pair ends `kRoom` before the next real frame is due; readiness is counted from the arrival only when the presenter was free for the frame (`startedFrom_`), so its own wait never feeds it. The idea is PushFPS 4.8's pair phase (Veyra's engine); a simulation showed it evens the gaps and that anchoring to a steady clock instead makes the motion less accurate, so it was not done. CI runs it on WARP (TestGame11, 3X, VRR, log line `even timing:`; there a frame is ready later than the cap, so it waits nothing extra: the path and the frames are checked, not its effect); nobody has seen it on a real screen | `src/engine/Engine.cpp` |
| Who owns a shared texture, and every wait's end | the steps `src/core/SlotOwnership.h` (pure: Free, Writing, Queued, Reading, Held, Stuck; `tests/unit/OwnershipTests.cpp`), used by `Engine::acquire` / `submit` / `takeFrame` / `releaseSlot` / `reclaimStuck` / `dropQueued`; the game side's deadline before its copy in `src/front/Deliver.h` (`waitFree`, `busy`, `notHanded`); what happens on a failure, the deadlines and the lock rule: `docs/ENGINE_DESIGN.md`; failures acted out in test mode by `PUSHFPS_NATIVE_TEST_FAULT` (`Engine::testFault`: ready, key, free, pause, lost, throw, throw2; resize, resizetextures, resizeback, buffers, output), the build's steps "Faults in the hand-over of frames" and "A resize that fails changes nothing; presents of parts of the picture" |
| Frame generation | reference `src/fg/FgReference.h` (plain C++) and `src/shaders/fg_*.hlsl` (mirror it statement for statement), run by `src/engine/FgPipeline.cpp`; shared constants checked by `scripts/check_shader_constants.py` |
| AI picture enhancement (NVIDIA's model over every frame of the game's; off unless switched on, 64-bit, SDR pictures) | what it is, what it loads, how it fails, what was run: `docs/AI_PICTURE_ENHANCEMENT.md`. Rules and picture maths `src/enhance/EnhanceRules.h` (pure, `tests/unit/EnhanceTests.cpp`), mirrored statement for statement by `src/shaders/enh_encode.hlsl` / `enh_decode.hlsl` / `enh_compose.hlsl` / `enh_motion.hlsl`; the model is given the motion between frames (`enhance::motionFor`: the frame generation's backward field of the game's own two frames, so `Engine::process` analyses first, then enhances, then makes frames from the enhanced pictures along that motion; a new scene is known a frame late, `FgPipeline::cutBefore`); NVIDIA's interface in our own words `src/enhance/NgxAbi.h` (never reorder the parameter block's functions); finding, checking, loading and every guarded call `src/enhance/NgxRuntime.cpp`; the presenter's passes and the worker thread `src/enhance/Enhancer.cpp`; in the engine `Engine::picture(slot)` (what is shown and what frames are made from) and `show(..., original)`; menu `Ui.cpp` `tabEnhance`, app `launcher/Main.cpp` (`rememberPushFpsFolder`, the row); settings keys `AIPictureEnhancement`, `Enhance*`. The build's stand-ins for NVIDIA's two files `tests/games/FakeNgxCore.cpp`, `FakeNgxModel.cpp` (answer: `FakeModel.h` / `fake_model.hlsl`), pictures checked by `tests/integration/CheckEnhance.cpp`, the motion by `CheckEnhance --motion` (the stand-in writes out what it was handed), frames between enhanced pictures by `CheckFrames --enhanced` (motion from `gameA_` / `gameB_`, colours from the pictures); faults by `PUSHFPS_NATIVE_TEST_ENHANCE_FAULT`. In a real game the driver's core is never stopped and its Direct3D 12 device is kept (`NgxRuntime::stop`, `keptDevice`); while the model runs the engine's device and the model's queue go ahead of the game's on the card (`Enhancer::priority`). **One run with notes** (an RTX 50 card, a Direct3D 12 game with DLSS of its own, build 1.1.90: it ran, looked unsteady without motion, cost about 200 → 70 FPS with the model at 4K, and faulted inside NVIDIA's file when the core was stopped); since then the owner reports it tested on five RTX cards (7 December 2026, the row "Tested graphics cards"), without notes on what the changes did |
| A made frame measured where a fault would be | `src/fg/Quality.h` (pure: `worstPlace` of 16 x 9, `ssim`, `spreadOf` -> the worst tenth; `tests/unit/QualityTests.cpp`), printed by every `CheckFrames` run against the true frame with a plain blend beside it. **Measurements with no pass mark of their own**: give one a pass mark only from numbers several builds have printed |
| What has run where, what was measured, what is not built | `docs/COMPATIBILITY_MATRIX.md` (a row is added from a report, never from a guess), `docs/PERFORMANCE_RESULTS.md` (measured numbers only, each with what it was measured on), `docs/ROADMAP.md` (what is not built and what each thing waits for), `CHANGELOG.md`, `docs/FEATURE_PARITY_MATRIX.csv`, `docs/ENGINEERING_BASELINE.md` |
| Tested graphics cards | the list in `README.md` (`### Tested graphics cards`), `website/index.html` (*What you need* and the FAQ "Do I need a new graphics card?") and `docs/COMPATIBILITY_MATRIX.md` ("By hardware and Windows"): GeForce RTX 5090, RTX 5070, RTX 4080, RTX 4070 and RTX 2080, and Radeon RX 9070 XT, on the owner's word (7 December 2026: "everything has been tested on" them). The report has no detail: no games, no graphics libraries, no version, no Windows, no screens, no numbers. So "tested" = used with real games: a compatibility list and never a speed ranking. Add a card only from the owner or from a report, never a number nobody measured (`docs/PERFORMANCE_RESULTS.md`), and keep the three places the same. The notes in this table and in the lessons that say a path or a part has run nowhere or was judged by nobody (the keyed-mutex and interop paths, a card's encoder with the new settings, real stores' records, a whole update from GitHub, a judged proposal) stand until a report says that very thing ran: the owner's word names cards, not those |
| Native HDR, sharpening, colour, the menu's composite | reference `src/hdr/HdrReference.h`, shader `src/shaders/present.hlsl`, `src/engine/PresentPass.cpp` |
| Recording, instant replay, comparison clips (the owner's request: PushFPS's options) | plan `src/record/RecordPlan.h` and sound timeline `AudioTimeline.h` (pure, tested in `CoreTests`), `Encoder.cpp` (Media Foundation looked up at run time, never linked: an "N" Windows still starts games; H.264/HEVC + AAC, fragmented MP4 made standard at the end, no B-frames so pieces join), `SoundCapture.cpp` (process loopback = the game's own sound only; microphone), `Labels.cpp` (GDI badges), `Recorder.cpp` (presenter side: targets and the `rec_compose.hlsl` NV12 pass; writer thread: encoding, sound, replay pieces; file thread: closing, joining); how a file is finished and what is called saved: `RecordFinish.h` (pure, over an abstract folder; `tests/unit/RecordTests.cpp` breaks every operation), `Encoder::plays`, `docs/RECORDING.md`, test faults `PUSHFPS_NATIVE_TEST_RECORD_FAULT` (standard, damaged, rename, close, taken, piece); the engine draws each shown frame into it in `Engine::show`; menu tab and keys (menu modifiers + R/S/C/M) in `Ui.cpp`/`Overlay.cpp`; CI records through the D3D11 test game on WARP and checks each file with `tests/integration/CheckRecording.cpp`. **An encoder is never opened on the writer thread** (`Writer::open`: a thread of its own; `takeReady` gives a ready encoder its output at a frame: at once where nothing of its kind is being written, else when the file being written is `due`, so one ends and the next begins with the same frame; the replay's pieces, a recording's parts and every first file go this way; `discardOpening` for one that will not be used; sound stays on while an encoder that wants it is opening). What the encoder is asked for: `rec::recordEncoding` (picture quality 0 best, 1 high, 2 smaller, 3 near lossless; `recordRate` 0 automatic, 1 own bit rate, 2 constant, 3 constant quality at `recordLevel`; keyframe seconds, speed, sound kbit/s), `Encoder::tuned()` false when the encoder refused part of it (said once as a note, and in the log line of every file). Parts: `partEnds` / `partSoon` / `partName`, `Writer::Parts`, settings `RecordSplitMinutes` / `RecordSplitMb`; test mode `PUSHFPS_NATIVE_TEST_PART` (seconds) and `_PART_KB`. The rows are shared by the menu and the app (`src/ui/Rows.h` `recordingRows`, `recordingAdvancedRows`, `compareRows`). Room on the drive: `rec::roomLeft` (`Room::Low` one note, `Room::Full` a recording or clip is stopped and saved, the replay switched off and tried again a minute later), `Writer::watchRoom` every 3 s, test fault `full`. The build machine has Windows' software encoder only: **no graphics card's encoder has been asked for these settings** |
| The app's installer and signed updates | rules `src/core/UpdateRules.h` (pure, `tests/unit/UpdateTests.cpp`), `launcher/Update.cpp` (WinHTTP with GitHub's hosts only and redirects checked by hand, CNG signature and SHA-256, install/uninstall), key `launcher/UpdateKey.h`; releases publish `PushFPS-Native.exe` (GitHub renames spaces), both DLLs, the zip, `SHA256SUMS.txt` and its `.sig`; a test signature in `tests/data/update` (`-text` in `.gitattributes`) proves Windows accepts the release key's signatures. **Putting an update in place is a transaction with a way back** (`src/core/UpdateTransaction.h`, pure over an abstract folder; `tests/unit/UpdateTxTests.cpp` breaks every operation and cuts the power at every step; `docs/UPDATES.md`): `keep` (the running version into `previous\` with `previous.ini`), `switchTo` (journal `update-state.ini`: switching, then installed), `atStart` (a cut-off switch or way back, and a version that began `kStartsAllowed` times without running well, go back), `healthy`, `back`, `tidy`. On a real folder `launcher/Update.cpp`: `AppFs`, `updateAtStart` (first thing in `wWinMain`; a copy started from `previous\` puts itself back), `confirmHealthy` (`filesRight`: both libraries there, this version, their own architecture, and after an update every program against the signed list kept in `update\`), `finishUpdate` (the old app starts the new one with `--after-update <its process>` and goes back when it ends without its word; one still running is left alone), `goBack`, `canGoBackTo`. Command line `--update-state`, `--settle-update`, `--go-back`, `--finish-update`. After going back, `refresh(..., backFrom)` gives the games that got the given-up version this one's file again. The build's step "The app's own update on a real folder". **A whole update from GitHub has been played by no test** (its files need the release key's signature) |
| What PushFPS's Native mode relies on (PushFPS and VeyraPushFPS bring a copy of the app along and drive it from their own page) | `docs/FAMILY_CONTRACT.md` (read from PushFPS 4.7.1): `--check <exe> --json` (the last line that begins with `{`, `schema` 1, the fields it reads), `--install [--keep-other] [--offline]`, `--remove`, the exit codes it has words for; `app.ini` holds only the safety notice and the `Game=` lines, because PushFPS writes exactly those back when it saves the list (`src/core/AppList.h`; this app's own settings are in `app-view.ini`); the thirteen settings keys PushFPS writes keep their names and ranges. Held by `tests/unit/FamilyTests.cpp` and the build's step "What PushFPS's Native mode relies on". The document also says what a PushFPS that moves its pin to this version must do on its side (exit code 13 and the player's word, `settingsFile`, 32-bit games): **that is PushFPS's change, in its repository, never part of a PushFPS Native release** |
| The swapchain's answers against Windows' own | `docs/DXGI_CONTRACT.md` (every call of IDXGISwapChain to 4: who answers it); `tests/games/SwapContract.cpp` prints one line a call, the build runs it alone and with PushFPS Native and compares (step "The swapchain's answers, held against Windows' own"); a line that may differ is listed with its reason in `tests/ci/swap-contract-allowed.txt`, and a listed line that no longer differs fails the build too |
| "Share these settings": a game's settings as a preset, a few lines of text to give to someone or take from someone | `src/core/Preset.h` (pure: `kKeys` is everything a preset may set; `exportText`, `read` -> `Import{ok, why, next, changes, ignored, madeFor}`; plain decimal numbers only, `plainNumber`; whatever is not in `kKeys` is exactly as it was afterwards, which `read` checks itself; `tests/unit/PresetTests.cpp`, also 4000 made-up texts), the app's card `cShare` (`Ui::copyPreset` / `readPreset` / `applyPreset`, the clipboard through ImGui; Undo is Optimise's), command line `--export-preset <exe>`, `--import-preset <exe> <file> [--apply]`; the build's step "A preset is names and numbers, and changes only its own settings"; `docs/GAME_FILES.md`. **A key is added to `kKeys` only if it is about the game and not about the person's PC, screen, keys or recordings, and never one that is a path or a switch for a feature that loads other files** |
| "Write a report": one text file about a game, for the person to read and send themselves (nothing is ever sent by the app) | `src/core/Report.h` (pure: `compose`, `safe`, `withShortPaths` (a path becomes its last folder and file), `withoutWord` (the user's and the PC's name), `settingsForReport` (without `GamePath` and `RecordFolder`), `tail`; `tests/unit/ReportTests.cpp`), `launcher/Main.cpp` `writeReport` (the button in the help card, `--report <exe>`; the file goes to `%LOCALAPPDATA%\PushFPS Native\reports`); the build's step "A report about a game names nobody". **Anything new that goes into a report goes through `report::safe`** |
| The menu and readout (Dear ImGui into their own texture) | `src/engine/Overlay.cpp`, `Ui.cpp`, `Input.cpp`; settings `src/core/Settings.h` (INI, pure), `src/engine/Store.cpp` |
| The app | `launcher/Main.cpp` (window and command line), `launcher/Install.cpp` (scan, install, remove, repair, refresh) |
| A change to a game's folder is a transaction | the steps `src/core/InstallTransaction.h` (pure, over an abstract `Fs`: `install`, `remove`, `recover`, `tidy`, the record `pushfps-native-install.ini` and the journal; `tests/unit/InstallTests.cpp` breaks every operation), on a real folder `launcher/InstallFs.cpp` (true path, refused places, the lock per folder, `inUse`, SHA-256 `src/core/Sha256.h`; test faults `PUSHFPS_NATIVE_TEST_INSTALL_FAIL` / `_DIE`, only with `PUSHFPS_NATIVE_TEST_DIR`); what it does and how to get out by hand: `docs/SECURITY_AND_INSTALL_RECOVERY.md` |
| The ways out when a game does not start (none starts the game) | the app's `--disable` / `--enable` and the panel's Switch off / Switch on again (`launcher/Main.cpp` `setEnabled`: only the game's settings file, a damaged one moved aside as `.ini.damaged`, read back afterwards; `settings_file::looksWritten` in `src/core/Settings.h`), Repair (offered whenever PushFPS Native is beside the game), Remove; every change the app makes goes to `logs\app.log` (`appLog`); `--check --json` `enabled` (revision 3); the build's step "Getting out without starting the game"; `docs/SECURITY_AND_INSTALL_RECOVERY.md` |
| Finding games and their own programs (the first person to try a Steam game chose the starter in its top folder: nothing happened) | rules `src/core/GameFinder.h` (pure; `tests/unit/FinderTests.cpp`): `realProgram` (a small program that links no graphics library, with exactly one program that can be the game in `<project>\Binaries\Win64|Win32|WinGDK` below it, never under `Engine`, never a helper), `libraryPaths`, `manifestOf`, `notAGame`; what Steam starts for a game: `steam::Facts::launch` and `windowsPrograms` in `SteamInfo.h` (nothing that leaves the game's folder); on this PC `launcher/Discover.cpp` (`steamGames`, `realProgram`, `programsOf`; libraries on this PC's own drives only); the app: "Steam games", `Ui::add` (a chosen starter becomes the game itself, and the app says so), the warning and "Switch to the game itself" for an entry that is a starter; command line `--steam-games`, `--find-program <folder>`, `--check --json` `starterFor`; tested with the pretend Steam library (`scripts/make_steam_fixture.py`: an Unreal-style game, launch records; `PUSHFPS_NATIVE_TEST_STEAM` adds it to the list, in the app only) |
| The games of this PC in the app's list, found by themselves (the owner, 6 December 2026: "auto detect actual games ... Make sure it doesnt detect random apps or programs. Only games"; red when PushFPS Native is not in a game, green when it is) | what counts as a game, pure: `src/core/GameSources.h` (`tests/unit/SourcesTests.cpp`): only what a store's own record on the PC says is an installed game (Steam: `steamKindIsGame` on the record's `type`; the Epic Games Launcher's `.item` files: `epicGame`, the launcher's own "games" category; GOG's registry keys: `gogGame`; Ubisoft Connect's: `ubisoftGame`; the EA app's `__Installer\installerdata.xml`: `eaInstallerData`, `eaGame`), or a program Windows lists as installed whose folder is laid out as an engine lays a game out (`engineGame`: Unity, Unreal Engine, Godot, GameMaker; `ownFolder`); a small JSON reader of its own (`json::parse`); `addOnce`, `coveredBy` (one game, one line). Never a guess from what a program links: a program that draws with Direct3D is not a game by that. On this PC `launcher/Discover.cpp` `foundGames` (read-only, local drives only; `settle` makes a record ready: its folder is here, its program is the game's own and can be started, or the records do not say which and the person chooses once), `iconPixels`; one read of Steam's files for a whole run: `steam::Cache` (`src/core/SteamLookup.h`). The app: `Library` (a thread of its own; `folders()` is held while a game's folder is looked at or changed), `Entry`, `Ui::takeNews` / `sortList` / `keep` / `drop` (a found game is hidden, not forgotten: `Hidden=` in app.ini), `stateColour`, `drawIcon`, the app's own settings sheet (`FindGames=0` turns finding off). A game the person installs to or changes a setting of is kept in their own list (`Game=`), so an update of the app finds it. Command line `--games [--json]`. Tested with pretend records of every store beside things that are not games (`PUSHFPS_NATIVE_TEST_SOURCES`: a folder's `epic` subfolder and `HKCU\Software\PushFPS Native Test Sources`; they only add to what is listed), and the build fails when one of the build machine's own installed programs is taken for a game. **No real store's record has been read by it on a real PC**: the layouts are the ones those stores are known to write. Not found: Xbox app games, itch.io, games with no store and no entry in Windows' list ("Add a game" is for those) |
| What a game ran at, measured inside it, and "Optimise this game" (the owner, 6 December 2026: "click 'optimise for this game' ... It reads your pc hardware and the game to see what pushfps native settings work best for you"; a card maker's app does this from its own laboratory's numbers for each game it supports, which PushFPS Native neither has nor downloads: it measures on the player's own PC instead) | the session: `src/core/SessionReport.h` (pure, `tests/unit/SessionTests.cpp`): `Collector` (a sample a second: the game's own frame rate, what was shown, frame generation's and the enhancement's cost; the middle second and a slow one, counted into steps), `write` / `parse` (an INI with `End=1` as its last line: a file cut off is no report; nothing in it names a person or a path), the names of a game's own upscaler and frame generation libraries. In the game `Engine::sampleSession` / `writeSession` (the presenter; written every half minute by a short thread of its own and at the presenter's end; a session under `kWorthKeeping` 20 measured seconds replaces no older one), `hooks::ownGraphicsLibraries`, file `paths::GameFiles::session` (`...\sessions\<the game's own name>.ini`). The rules: `src/core/Optimizer.h` (pure, `tests/unit/OptimizerTests.cpp`, which also runs 3800 combinations): `optimise(Pc, Game, Report, Settings, Goal)` -> `Plan` (each change with the value now, the one proposed and why; `advice` for what only the game's own options or Windows can change; `basis` says whether it goes by a session or by the hardware alone). It never promises a frame rate, never turns frame generation on below 30 FPS, never turns AI picture enhancement on unasked, changes PushFPS Native's settings only, and a proposal taken leaves nothing more to propose (the tests hold that). Every number it stands on is a named constant at the top of the file: change one only with its test. The PC: `launcher/Hardware.cpp` `readPc` (card, processor, memory, main screen, HDR; asked of Windows, read-only). The app: the band and sheet (`drawOptimise`, `Ui::makePlan` / `applyPlan` / `undoPlan`, the goal kept as `Goal=` in app.ini), the card "In the game: the last session" (`drawSession`); command line `--pc`, `--session <exe>`, `--optimise <exe> [--goal lower-delay\|balanced\|quality] [--apply]`, each with `--json`. The build's step "What a game ran at, and Optimise this game" plays a test game for half a minute on WARP, reads the session back, takes the proposal and checks that nothing is left to propose. **Not built: writing a game's own graphics options** (a maker's app does that with knowledge of each game's files; done blind it could break a game's settings). **No real game's session has been read, and no proposal has been judged by a person on a real card** |
| Each game's own settings file and log (two games called game.exe do not share them) | the rules `src/core/GameProfile.h` (pure; `tests/unit/ProfileTests.cpp`): a game is its program's true path, the plain `<exe>.ini` names its game inside (`GamePath=`), a second game of the name gets `<exe>.<8 digits>.ini` / `.log`, a moved game takes its settings along when there is no doubt; `src/core/Paths.cpp` `gameFiles`, `ownGameFiles`, `loadGameSettings`, `saveGameSettings` (one lock for game and app, the file chosen again at each save); the game reads its file again when the app changes it (`Store::tick`), and the app the game's (`Ui::followSettings`); the app claims at installation and for its list (`claimSettings`); `--check --json` `gameId`, `settingsFile`, `logFile`; the build's helper `Get-NativeLog` / `Get-NativeSettings` (`tests/ci/Native.ps1`: never build a log's name by hand) and its step "Two games with the same file name"; `docs/GAME_FILES.md` |
| Where it works at all: the four classes, the installation's identity, the player's word | `src/core/Eligibility.h`, `src/core/InstallIdentity.h`, `src/core/TrustedGames.h` (pure, `tests/unit/EligibilityTests.cpp`); `Hooks.cpp` `allowed()`; the app's `scan()` and `install()`; `docs/ELIGIBILITY.md`; the build's steps "PushFPS Native does nothing where it should not" and "Steam's record of a game" (the fixture's later states: `turned`, `broken`, `absent`) |
| Steam's record of a game (VAC, MMO, multiplayer only refused; online play too = the player's word to play offline, `--offline`, exit 8) | rules and readers `src/core/SteamInfo.h` (pure: app manifest, `appinfo.vdf` v39-41 and the v42 shards of November 2026, `judge`), files `src/core/SteamLookup.cpp` (registry, manifests, the shard `appinfo_XX.vdf`), used in `Hooks.cpp` `start()` and `Install.cpp` `scan()`; reminder `src/core/Session.h` `onlineToo`; tests `tests/unit/SteamInfoTests.cpp` (g++ too, ASan/UBSan) and the CI step with `scripts/make_steam_fixture.py` (a second writer of the formats). Category 8 = VAC; the v42 layout is SteamDB's description (ValveResourceFormat/SteamAppInfo, MIT): re-check it when Steam changes the magic |
| Tests | `tests/unit` (pure, also g++), `tests/games` (test games for D3D8, 9, 10, 11 (`--depth`), 12, OpenGL and Vulkan, `OtherMod` as another mod's dxgi), `tests/integration/CheckFrames.cpp` (GPU frames vs reference and vs truth, `--depth`); test mode in `src/engine/TestDump.cpp` (only with `PUSHFPS_NATIVE_TEST_DIR`) |
| Brand | `scripts/brand/make_logo.py` (icon: PushFPS chevrons in corner marks; wordmark: PushFPS logo with "Native"), `make_og.py` |

## Safety rules in the code

- **What could not be checked is not taken for safe, and what does not fit does nothing**
  (`docs/ELIGIBILITY.md`). The DLL works only where its app installed it: the note
  `pushfps-native-target.txt` and the record `pushfps-native-install.ini` must be there, readable and fit
  the library name, the program, the folder and the DLL's own SHA-256 (`src/core/InstallIdentity.h`,
  `Hooks.cpp` `installedHere()`); a copy put there by hand, another program in the folder (a launcher, a
  crash reporter), a renamed, moved or copied game and a changed file all get Windows' own behaviour.
  There is no test-mode way round this: the build installs with the app (`tests/ci/Native.ps1`).
- A game is verified, offline-only, unknown or blocked (`src/core/Eligibility.h`, the same code in the
  app and in the DLL, asked at every start of the game). Offline-only and unknown need the player's word,
  written into the record (`--offline`, `--confirm-single-player`, the boxes in the app) and required by
  the DLL; blocked has no way round, in the app or anywhere. A Steam record that cannot be read makes a
  game unknown, never fine. The reviewed list (`src/core/TrustedGames.h`) is empty; an entry needs the
  evidence its header asks for.
- An anti-cheat module loaded while the game runs (`hooks::antiCheatLoaded`, asked every 2 s by the
  presenter) sets `session::shutOff`: `Store::settings()` then hands out a copy with everything off, the
  overlay closes, recording stops, for the rest of the session.
- The app installs the DLL of the game's architecture and refuses a folder with a program of the other
  architecture that loads the same library (it would no longer start).
- A second PushFPS Native in the same process (a game that loads two of the libraries) is passed on by the
  first (`calledByDriverImpl`: the caller module exports `PushFPSNativeVersion`).
- Swapchains made by a graphics driver for itself (callers in the driver store) are passed on.
- A file in a game's folder that is not PushFPS Native's own is only ever renamed: never deleted, never
  written over (`Fs::move` has no "replace"), never written through a link. PushFPS Native's own file is
  deleted only where its hash says it is that file; a file that cannot be read stops a recovery (the
  journal stays), it is never taken for "not ours".
- A recording is called saved only when the file is there and opens under the name told; what was
  recorded is deleted only after something at least as good opens; no file in the recordings folder is ever
  written over (`src/record/RecordFinish.h`, `docs/RECORDING.md`). `Encoder::join` writes to a name nothing
  has: never hand it a name that may exist.
- A settings file's text never makes a game open a path on another computer: whether the game a file
  names is still there is asked only of a path on a drive of this PC that is plugged in
  (`programStillThere` in `src/core/Paths.cpp`); everything else counts as still there.
- Every `--check --json` field keeps its name and meaning; new ones are added (`revision` counts up).
- No log line holds the Windows user's name: every line of a game's log and of the app's log goes through
  `redact::withoutUserFolder` (`src/core/Redact.h`), which writes the user's own folder as `%USERPROFILE%`.
  A new log, or a new way of writing one, goes through it too. Nothing that names a person, their PC or
  what they play goes into the repository, a commit message or a pull request: what a tester's log shows
  is recorded as the kind of card and the kind of game, never as theirs.
- The presenter reads a shared texture only while it owns it (`own::mayRead`), and with a keyed mutex only
  after `AcquireSync` returned `S_OK` (a timeout and an abandoned mutex are success codes, and are not
  ownership). `ReleaseSync` only for a key that was given, once (`own::keyGoesBack`). A hand-over that
  fails makes the texture Stuck, never free on a guess. A refused step is logged as `ownership:` and
  fails the build.
- No wait without an end on a thread the game needs: every wait in `docs/ENGINE_DESIGN.md`'s table has a
  deadline, and a value is waited for on the processor with a deadline before a wait for it is queued on
  a graphics queue. `Engine::pause()` can fail: its caller then changes nothing and calls `resume()`.
- A resize is all or nothing (`docs/ENGINE_DESIGN.md`): everything is checked before anything changes;
  when a step fails everything is made again as it was, and the game's own buffers are replaced only once
  every new one exists. Where that cannot be (Direct3D 9, OpenGL and Vulkan have their new size already;
  or putting back failed) the engine is `unusable()`: no frame textures, no frame taken, the game told,
  until a resize works. Never leave frame textures of one size beside game buffers of another.
- `Present1`'s dirty rectangles and scroll, and `ResizeBuffers1`'s nodes and queues, are honoured or
  refused, never taken and ignored (`GameSide::composePartial`, `presentsFrom`).
- A present that hands no frame over calls `Engine::notHanded()`: a game that waits for its latency
  object before every frame must never wait for a frame that will not come.
- A lost device and a second exception in the presenter are told to the game (`Engine::lost()`,
  `status()`), never shown as a working picture.
- Every call into NVIDIA's files (AI picture enhancement) is made by the enhancement's own worker thread,
  inside a guard that turns a fault into a failure; never from the presenter or a thread the game needs. The
  presenter waits for the model's answer with a deadline shorter than its own limit for stopping (4 s, then
  1 s, against 5 s), and a worker that never comes back is left behind when the game closes, not waited for.
  A failure ends the feature for the session; it never fails a frame.
- Nothing of the environment makes a real game load code: test mode's stand-ins for NVIDIA's files are taken
  only in a program whose name is a test game's.

## Lessons (do not relearn)

- `DllMain` loads nothing (`src/proxy/Proxy.cpp`): the real library and a kept mod are loaded at the first
  call of any export (`ensure()`), with no lock of ours held while Windows loads; a kept mod that calls
  back while it is being loaded gets System32's functions (`loading()`). Anything that runs from an
  export must start with `proxy::ensureLoaded()` or return early while `proxy::loading()`. A function the
  real library lacks answers as `src/proxy/exports.txt` says for it (`?hr:N`, `?zero:N`, `?fn:N`, N = the
  32-bit argument bytes), or stops the program with a log line: never one answer for all.
- In a pwsh step the step's result is the last program's exit code: after a program that was meant to
  fail, end the step with `exit 0`.
- `<windows.h>` defines `near`, `far` and `small` as macros: never a name of those in a header a Windows
  file includes, test games included (`tests/unit/WindowsHeadersTest.cpp` compiles the pure headers after
  it). It happened twice in one day.
- The Direct3D runtimes call a texture's own `GetDesc` to validate views: the typed-format answer is
  given only to callers outside Windows' graphics modules (`calledByRuntime`), or D3D11 refuses the sRGB
  views the typeless back buffers exist for.
- The DLL must never link `dxgi.lib` (it is `dxgi.dll`); it finds the system's functions by
  `GetProcAddress` on `System32\dxgi.dll`. Any import missing on a supported Windows stops the game
  from starting: look newer functions up at run time.
- A function with `__try` may hold no C++ object with a destructor (C2712).
- A function declared in a header and never written compiles everywhere and fails only at the link: the
  local check links the app as well as the DLL since the D3D9-to-Vulkan commit did exactly that.
- A shader pass binds at most `FgPipeline::kInputs` inputs: raise it before adding one, or the extra input
  is silently unbound.
- WARP shares no texture of a depth format (R24G8_TYPELESS refused): depth goes through R32_FLOAT twins,
  drawn on the game's device with its state put aside (`SwapDeviceContextState`).
- The Vulkan loader ignores `VK_DRIVER_FILES` in an elevated process, and CI's processes are elevated:
  lavapipe is registered in `HKLM\SOFTWARE\Khronos\Vulkan\Drivers`.
- Media Foundation's MP4 sink: B-frames reorder samples, and joining files without decoding then breaks
  their order: B-frames off. GitHub turns spaces in release asset names into dots.
- A block of constants is copied into its shader's constant buffer as bytes: a field at another offset than HLSL's
  packing gives it (a vector never crosses 16 bytes), or a block longer than the 64 bytes `FgPipeline` and `Enhancer`
  copy, compiles everywhere and is wrong only on screen (PushFPS 4.8 found one by reading offsets).
  `scripts/check_constant_layout.py` compares every pass's C++ block with its cbuffer, field by field; a new pass
  or shader with a cbuffer needs a line there.
- fxc runs with `/WX`: an integer division in a shader is a warning, so an error, and so is a
  function whose paths return early in a way fxc cannot follow (X4000): one return per path. `line`,
  `point` and `triangle` are HLSL keywords, never names.
- A texture still bound as a render target reads as black through a shader resource view (Direct3D
  replaces the view with nothing): let go of the targets before reading what was drawn. The recorder's first
  clips were black on every other frame.
- Direct3D 9 (not 9Ex) resets only once every default-pool object is gone, PushFPS Native's own event query
  included: release it before Reset, make it again after.
- Direct3D 10 opens no keyed-mutex texture made by Direct3D 11 on Windows' software renderer (E_INVALIDARG; the
  probe `tests/games/ShareProbe10.cpp` prints every kind in CI): the game side then asks the engine for plain
  shared textures handed over on the processor (`Engine::fallBackToProcessorSync`). CI runs only that path;
  the keyed-mutex path, used on cards that open them, has run on no machine yet.
- In command-line mode the app has not started COM: anything that needs it (the Start menu shortcut) starts
  it itself.
- A 32-bit test game computes its scene with the 32-bit runtime's float functions, a step off the 64-bit
  checker's in a few pixels: CheckFrames matches frames within 3/255.
- `scripts/local_check.sh` reads the sources while it runs (minutes): never change a header for a mutation
  test while it is running, or it compiles the mutation.
- A string replaced with Python's `str.replace` is replaced everywhere it stands: the line that uploads a
  frame's pixels is in the plain loop as well as in `process()`. Assert the count before replacing.
- Gather returns (x0,y1), (x1,y1), (x1,y0), (x0,y0) in x, y, z, w; it is taken at the four texels' shared
  corner so the hardware picks exactly them.
- A made-up name in a test is made up. An example of "a user's name" in `tests/unit/ReportTests.cpp` was the
  owner's own first name, in eight pushed commits of four branches; they were rewritten before anything
  reached `dev` or `main`, and GitHub keeps the replaced commits reachable by their number until its support
  removes them. Before every push, search the tree and every commit about to be pushed for anything that
  names the owner, a tester, their PC or their accounts, test strings and comments included.
- A pass mark for an average is for a run long enough to have one. The first release build of 1.2.0 failed,
  and published nothing, on "more than 5 dB closer to the truth than a blend on average" over the four made
  frames that had a truth in one run (AI picture enhancement: only the frames before the model starts have
  one; three builds had two such frames and passed with 5.14 dB, the fourth had four and 4.96 dB). Fewer
  than `kFramesForAnAverage` frames are held to a floor each (`tests/integration/CheckFrames.cpp`). A check
  whose sample depends on the build machine's timing needs a mark that holds for every sample it can get.
- A release build can fail where its pull request's builds passed: it is a new run on a machine with its own
  timing. A failed build publishes nothing; fix the cause, push, dispatch again (1.2.0: build 47727291678
  failed, 47728474194 published).

## Building and testing

`cmake -S . -B build -G "Visual Studio 17 2022" -A x64 && cmake --build build --config Release`.
Locally without Windows: `scripts/local_check.sh` (llvm-mingw: compiles and links everything, shaders as
stubs) and `g++ -std=c++20 -O2 tests/unit/<Test>.cpp` for the pure tests. The CI (`build.yml`) runs the
unit tests, the export check, both test games through PushFPS Native at 2X/3X/4X on WARP with the frame
check, the off switch and anti-cheat refusal, the app's install/keep/remove round trip, and photographs
the menu.

## Releasing

A release is the owner's call. `packaging/release-notes/vX.Y.Z.md`, then
`gh workflow run build.yml -R DosukaSOL/PushFPS-Native --ref main -f release_tag=vX.Y.Z` (or push the
tag). The release job publishes the zip, the updater's three files, `SHA256SUMS.txt` and, when the secret
`UPDATE_SIGNING_KEY` is set, `SHA256SUMS.txt.sig` (it checks the key's fingerprint is the app's,
01a5c79c632e7296). Without the secret a release still publishes, and the app refuses it as an update. The
package changes the PushFPS family's `--check --json` only by adding fields; PushFPS and VeyraPushFPS pin a
Native version of their own (`NATIVE_TAG` / `packaging/native.json`): moving them is theirs, never part of a
Native release.
