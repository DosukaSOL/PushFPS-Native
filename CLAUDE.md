# PushFPS Native — notes for Claude and other agents

PushFPS Native is the PC-game member of the PushFPS family (https://github.com/DosukaSOL/PushFPS):
a `dxgi.dll` placed beside a single-player Direct3D 11 or 12 game that adds frame generation, Native
HDR, sharpening and a live in-game menu, plus an app that installs it. Owner: DosukaSOL. Repository:
https://github.com/DosukaSOL/PushFPS-Native. Website: https://dosukasol.github.io/PushFPS-Native/
(`website/`, published by `.github/workflows/pages.yml`).

## Rules

1. **Safety is the product's first feature.** The anti-cheat guard (`src/core/AntiCheat.h`, used by the
   DLL in `src/hooks/Hooks.cpp` `start()` and by the app in `launcher/Install.cpp`) is never weakened,
   bypassed or made optional, and the app never gets an override for it. Every user-facing text that
   explains installing says: single-player games without anti-cheat only, and why (anti-cheat cannot
   tell it from a cheat; accounts get banned). Add names to the lists when a game or anti-cheat is
   reported; never remove one without a reason written in the commit.
2. **No network code**, in the DLL or the app: no update check, no telemetry, no downloads. Links open
   in the browser. Nothing is written outside `%LOCALAPPDATA%\PushFPS Native` except the one `dxgi.dll`
   (and a kept mod's rename to `dxgi.chain.dll`) the app puts beside a game when the user asks.
3. **Anything PushFPS Native cannot handle goes to Windows untouched.** `createSwapChainProxy` returns
   `S_FALSE` (the game gets a real swapchain) for any unusual request or failure; never fail the game's
   call because of PushFPS Native.
4. **No vendor SDKs, models or marks.** No NVIDIA/AMD/Intel code or files; marketing describes features,
   never "DLSS", "RTX HDR" or vendor logos as ours (a factual comparison in the FAQ is fine).
5. **Commits** are the owner's: `git -c user.name=DosukaSOL -c user.email=DosukaSOL@users.noreply.github.com`,
   never a private address. Work on `dev`; `main` gets what is released.
6. **Be honest about verification.** The CI runs everything on WARP (Windows' software renderer); say
   "on WARP" for that, and never claim a real graphics card or a real game was tested unless one was.

## Map

| What | Where |
|---|---|
| The proxy: every export of Windows' `dxgi.dll`, loading the real one (or `dxgi.chain.dll`) | `src/proxy/` (`dxgi.def`, `thunks.asm` for MSVC, `thunks_gnu.S` for local checks, `ExportList.h` generated with them) |
| Hooks (MinHook): swapchain creation, views and GetDesc of typeless back buffers, raw input while the menu is open | `src/hooks/Hooks.cpp` |
| The swapchain the game gets (IDXGISwapChain4) | `src/swapchain/SwapChainProxy.cpp`; the game's side (its back buffers and the copy into the shared texture) in `GameSide11.cpp` / `GameSide12.cpp` |
| The engine: own D3D11 device, own swapchain, three shared textures, two shared fences, presenter thread | `src/engine/Engine.cpp` |
| Frame generation | reference `src/fg/FgReference.h` (plain C++) and `src/shaders/fg_*.hlsl` (mirror it statement for statement), run by `src/engine/FgPipeline.cpp`; shared constants checked by `scripts/check_shader_constants.py` |
| Native HDR, sharpening, colour, the menu's composite | reference `src/hdr/HdrReference.h`, shader `src/shaders/present.hlsl`, `src/engine/PresentPass.cpp` |
| The menu and readout (Dear ImGui into their own texture) | `src/engine/Overlay.cpp`, `Ui.cpp`, `Input.cpp`; settings `src/core/Settings.h` (INI, pure), `src/engine/Store.cpp` |
| The app | `launcher/Main.cpp` (window and command line), `launcher/Install.cpp` (scan, install, remove) |
| Steam's record of a game (VAC, MMO, multiplayer only refused; online play too = the player's word to play offline, `--offline`, exit 8) | rules and readers `src/core/SteamInfo.h` (pure: app manifest, `appinfo.vdf` v39-41 and the v42 shards of November 2026, `judge`), files `src/core/SteamLookup.cpp` (registry, manifests, the shard `appinfo_XX.vdf`), used in `Hooks.cpp` `start()` and `Install.cpp` `scan()`; reminder `src/core/Session.h` `onlineToo`; tests `tests/unit/SteamInfoTests.cpp` (g++ too, ASan/UBSan) and the CI step with `scripts/make_steam_fixture.py` (a second writer of the formats). Category 8 = VAC; the v42 layout is SteamDB's description (ValveResourceFormat/SteamAppInfo, MIT): re-check it when Steam changes the magic |
| Tests | `tests/unit` (pure, also g++), `tests/games` (D3D11 and D3D12 test games, `OtherMod` as another mod's dxgi), `tests/integration/CheckFrames.cpp` (GPU frames vs reference and vs truth); test mode in `src/engine/TestDump.cpp` (only with `PUSHFPS_NATIVE_TEST_DIR`) |
| Brand | `scripts/brand/make_logo.py` (icon: PushFPS chevrons in corner marks; wordmark: PushFPS logo with "Native"), `make_og.py` |

## Safety rules in the code

- The app writes `pushfps-native-target.txt` (the game's program name) beside `dxgi.dll`; the DLL stays
  out of every other program in that folder (launchers, crash reporters load the same `dxgi.dll`).
- The app refuses a folder with a 32-bit program in it: a 64-bit `dxgi.dll` would stop it starting.
- Swapchains made by a graphics driver for itself (callers in the driver store) are passed on.

## Lessons (do not relearn)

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
- fxc runs with `/WX`: an integer division in a shader is a warning, so an error, and so is a
  function whose paths return early in a way fxc cannot follow (X4000): one return per path. `line`,
  `point` and `triangle` are HLSL keywords, never names.
- Gather returns (x0,y1), (x1,y1), (x1,y0), (x0,y0) in x, y, z, w; it is taken at the four texels' shared
  corner so the hardware picks exactly them.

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
tag). The release job publishes the zip and `SHA256SUMS.txt`.
