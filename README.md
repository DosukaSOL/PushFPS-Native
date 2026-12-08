<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/pushfps-native-logo.png">
  <source media="(prefers-color-scheme: light)" srcset="assets/pushfps-native-logo-light.png">
  <img src="assets/pushfps-native-logo.png" alt="PushFPS Native" width="440">
</picture>

### Frame generation, HDR and a live settings menu for your single-player PC games.

PushFPS Native sits between a game and Windows and works on every frame the game shows: it makes the
frames in between, turns an SDR picture into HDR, sharpens it, and lets you tune all of it while you play.
It works with games on Direct3D 8, 9, 10, 11 and 12, OpenGL and Vulkan, 32-bit and 64-bit, from the
early 2000s to today. Its app finds the games on your PC by itself and proposes the settings for each one
from how the game really runs there.

[![Download for Windows](https://img.shields.io/badge/Download-Windows%2010%20%26%2011-89F52A?style=for-the-badge&logo=windows&logoColor=0D1A04&labelColor=89F52A)](https://github.com/DosukaSOL/PushFPS-Native/releases/latest)
&nbsp;
[![Website](https://img.shields.io/badge/Website-dosukasol.github.io%2FPushFPS--Native-1b1b20?style=for-the-badge)](https://dosukasol.github.io/PushFPS-Native/)
&nbsp;
[![Discord](https://img.shields.io/badge/Discord-PushFPS-1b1b20?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/N88znNpSgC)

[![Latest release](https://img.shields.io/github/v/release/DosukaSOL/PushFPS-Native?style=flat-square&color=89F52A&label=release)](https://github.com/DosukaSOL/PushFPS-Native/releases)
[![Build](https://img.shields.io/github/actions/workflow/status/DosukaSOL/PushFPS-Native/build.yml?branch=main&style=flat-square&label=build)](https://github.com/DosukaSOL/PushFPS-Native/actions/workflows/build.yml)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-89F52A?style=flat-square)](LICENSE)

<sub>Part of the <a href="https://github.com/DosukaSOL/PushFPS">PushFPS</a> family. PushFPS is for consoles through a capture card; PushFPS Native is for games on your PC.</sub>

<br>

<img src="assets/screenshots/menu.png" alt="The PushFPS Native menu open over a game: one page of cards, the frame generation card open" width="836">

<img src="assets/screenshots/menu-recording.png" alt="The menu's recording card: record, comparison clips, size, picture quality, sound and the instant replay" width="424"> <img src="assets/screenshots/menu-ai.png" alt="The menu's AI picture enhancement card: the look, tone, detail and the size the model works at" width="424">

<img src="assets/screenshots/app.png" alt="The PushFPS Native app: the games found on this PC at the left, red while PushFPS Native is not in them and green when it is; the chosen game's page at the right, with Optimise this game" width="836">

<sub>The menu and the app as the build photographs them, on Windows' software renderer; the games in the app's list are the build's test games.</sub>

</div>

---

> [!WARNING]
> **Single-player games without anti-cheat only.**
> PushFPS Native runs inside the game's own process and changes what the game draws. That is exactly
> what anti-cheat software is built to find, and it cannot tell a frame rate tool from a cheat: using
> PushFPS Native in a game with anti-cheat, or in any online game, can get your account banned, and
> some bans are permanent. PushFPS Native refuses to install where it finds an anti-cheat and switches
> itself off in such games, but it cannot know every game, and it cannot keep a game offline for you.
> Switched off, its file is still loaded by the game: **before you play a game online, remove PushFPS
> Native from it. When in doubt, leave it out.**

## What it does

<table>
<tr>
<td width="33%" valign="top">

**Frame generation**<br>
2X, 3X, 4X or adaptive: PushFPS Native works out how everything on screen moves between two of the
game's frames and draws the frames in between on your graphics card. A 60 FPS game fills a 120 or 240 Hz
screen, and adaptive mode turns an uneven 45 FPS into an even 120.

</td>
<td width="33%" valign="top">

**Native HDR**<br>
An SDR game on an HDR screen: mid tones stay where the game put them, highlights go up to your screen's
peak. Peak brightness, paper white, highlights and colour are yours to set.

</td>
<td width="33%" valign="top">

**Record it**<br>
Recordings, an instant replay of the last minutes and comparison clips (split, side by side, vertical
9:16 or a sweeping reveal) with the game's sound, as PushFPS records them. Ctrl+Shift+N opens the menu.

</td>
</tr>
<tr>
<td valign="top">

**Sharper made frames**<br>
A HUD that stands still is kept exactly as the game drew it. In Direct3D 11 games the game's own depth
buffer tells what is in front, so edges stay where they belong.

</td>
<td valign="top">

**Picture**<br>
Contrast-adaptive sharpening that adds no halos, plus brightness, contrast and saturation.

</td>
<td valign="top">

**Steady and responsive**<br>
A frame rate limit for the game, two pacing modes (V-Sync without tearing, or VRR for G-SYNC and
FreeSync screens), Lower delay, and an on-screen frame rate readout.

</td>
</tr>
<tr>
<td valign="top">

**Finds your games**<br>
The app lists the games on your PC by itself, from the stores' own records: red while PushFPS Native is
not in a game, green when it is. Only games, never other programs.

</td>
<td valign="top">

**Optimise this game**<br>
One button reads your PC and what the game really ran at, measured inside it, and proposes the settings.
Every change is shown with its reason first, and Undo puts it back.

</td>
<td valign="top">

**AI picture enhancement**<br>
NVIDIA's model over every frame of the game, with PushFPS's controls: for NVIDIA RTX cards with PushFPS
installed. Off unless you switch it on.

</td>
</tr>
</table>

Works with any graphics card that runs Direct3D 11: NVIDIA, AMD and Intel. Nothing from a graphics card
maker is needed or included; the frame generation and the HDR conversion are PushFPS Native's own.

## What you need

- Windows 10 (version 1809 or newer) or Windows 11, 64-bit. Direct3D 8 and 9 games need Windows 10
  version 2004 or newer (they are shown through Windows' own Direct3D 9 on 12); on an older Windows they
  run untouched.
- A graphics card that runs Direct3D 11, from NVIDIA, AMD or Intel.
- A game that uses **Direct3D 8, 9, 10, 11 or 12, OpenGL or Vulkan**, 32-bit or 64-bit. The app reads
  which one from the game's program.
- For Native HDR: an HDR screen with **Use HDR** switched on in Windows' display settings.

### Tested graphics cards

| | |
|---|---|
| NVIDIA | GeForce RTX 5090, RTX 5070, RTX 4080, RTX 4070, RTX 2080 |
| AMD | Radeon RX 9070 XT |

These are the cards PushFPS Native has been tested on with real games. It is a list of what it has run
on, not a ranking of speed: what frame generation costs depends on the card, and the readout in the game
shows it for yours. Other cards that run Direct3D 11 are expected to work and are not on the list yet.
Ran it on another card? **Write a report** on the game's page in the app makes the text file to
[send us](https://github.com/DosukaSOL/PushFPS-Native/issues). AI picture enhancement needs an NVIDIA RTX
card.

## Install

1. [Download the latest release](https://github.com/DosukaSOL/PushFPS-Native/releases/latest) and unzip
   it anywhere.
2. Start **PushFPS Native.exe** and read the notice. Choose **Install** to put it on this PC (a Start menu
   entry, removal in Windows' settings, and one-click updates), or keep using it from the folder.
3. Pick your game from the list at the left. The app finds the games on this PC by itself, from the
   stores' own records on your drive (Steam, Epic Games, GOG, Ubisoft Connect, the EA app) and from
   installed programs laid out the way a game engine lays a game out; it lists only games, and reads
   nothing from the internet for it. A game is **red** while PushFPS Native is not in it and **green** when
   it is. For a game it does not find, **Add a game** and choose its program (its `.exe`) yourself. Many games are started by a small program in their
   top folder that only starts the real one deeper down (every Unreal Engine game:
   `<name>\Binaries\Win64\<game>.exe`); beside the starter PushFPS Native would never be loaded, so the app
   takes the game's own program when you choose a starter, and says so. Then **Install**. The app puts one
   file beside the game's program, named after the graphics library the game uses: `dxgi.dll`,
   `d3d9.dll`, `d3d8.dll`, `opengl32.dll` or `vulkan-1.dll`. For a game that loads its library itself
   the app guesses; **Installed as** lets you choose. If the game's folder needs administrator rights,
   the app asks.
4. Start the game. A short notice says PushFPS Native is on; **Ctrl+Shift+N** opens its menu.

The app looks at a game before it installs anything: if it finds an anti-cheat (Easy Anti-Cheat,
BattlEye, Vanguard and others) or knows the game as an online one, it refuses, and nothing in the app
lifts that.

A game **nobody could check** (one that is not on Steam, such as an Epic or GOG game, or a Steam game
whose record cannot be read on your PC) is not taken for safe: the app installs only after you have ticked
*This is a single-player game without anti-cheat, and I play it offline*. That is your word, and your
account. If you are not sure, leave it out.

### Steam games

For a Steam game, PushFPS Native also reads Steam's own record of the game from Steam's files on your
PC (the store categories Steam keeps in `appcache`; nothing is downloaded or sent):

- **Valve Anti-Cheat (VAC)**: refused. VAC bans an account from a game's secured servers when it finds
  a changed game there, and the ban is permanent.
- **Multiplayer without a single-player mode, or an MMO**: refused.
- **Single-player with online play as well** (a souls-like with online invasions, for example): the app
  asks you to confirm that you play offline, and the game shows a reminder every time it starts. Online,
  the game's own servers can ban a changed game, and PushFPS Native cannot keep the game offline for you.
- **Single-player only**: installed as usual.
- **Steam's record missing or unreadable**: the game counts as one nobody could check (above).

PushFPS Native asks again every time the game starts: it reads the same record, looks for an anti-cheat
beside the game and in it, and checks that it is the very file the app installed for that very program.
A game that gains VAC or online play in an update is caught at its next start; a copy of the DLL put
there by hand, a game that was renamed, moved or copied, and a file that was changed all get nothing. An
anti-cheat that is loaded while the game runs switches PushFPS Native off for the rest of that session.
The whole of it is in [docs/ELIGIBILITY.md](docs/ELIGIBILITY.md).

If another mod's file of the same name is already there (ReShade, for example), you can keep it: PushFPS
Native then loads it after itself.

## The app, game by game

Click a game and its settings are at the right, as cards that fold: the same settings as in the game's
menu, changed here also while the game runs.

- **Optimise this game** reads this PC (graphics card, memory, screen) and what the game really ran at in
  its last session, and proposes PushFPS Native's settings for it under one of three goals: lower delay,
  balanced or quality. Each change is listed with the value now, the value proposed and why; nothing
  changes until you take it, and **Undo** puts the settings back. It proposes PushFPS Native's own
  settings only, promises no frame rate, never switches frame generation on for a game that runs under
  30 FPS and never switches AI picture enhancement on for you. Before a game has been played with PushFPS
  Native it goes by the hardware alone, and says so.
- **In the game: the last session** shows what PushFPS Native measured inside the game: the game's own
  frame rate and its slow moments, what was shown, and what frame generation cost.
- **Share these settings** copies the game's settings as a preset, a few lines of text, and reads one
  someone gave you. Every change is shown before it is made. A preset holds names and numbers about the
  game's look and frame generation; it never changes your keys, your recordings, your folders or what is
  switched on ([what a preset is](docs/GAME_FILES.md)).
- **If the game does not start, or does not look right**: Switch off, Repair and Remove, none of which
  starts the game, and **Write a report**, which makes one text file for whoever helps you: the PC in a
  few words, what the app finds about the game, its settings, what it ran at and the end of the logs. It
  holds neither your Windows user name nor your folders, and the app sends it nowhere.

## In the game

**Ctrl+Shift+N** opens the menu: one page of cards that fold, each feature with its switch on its card.

| Card | What you can change |
|---|---|
| Frame generation | Off, 2X, 3X, 4X or adaptive (and its target); the game's depth; motion too fast to follow; Lower delay; pacing (V-Sync or VRR); Even frame timing; keeping still pixels real; the game's frame rate limit |
| AI picture enhancement | On or off; the look; the size the model works at; strength, tone, detail, colour and the fine-tuning; a split view to compare |
| Native HDR | On or off; peak brightness; paper white; highlights; colour; the game's gamma |
| Picture | Sharpening; brightness; contrast; saturation |
| Recording | Start and stop, markers, the instant replay and its length, comparison clips (layout, length, size, quality, labels); size, 9:16, quality, frame rate, HEVC, the game's sound, the microphone; files in parts and the encoder by hand |
| Readout and keys | The frame rate readout and its corner; the menu's key and size; the start-up notice |
| About and safety | Version, what the game uses, the safety notice, turning PushFPS Native off for this game |

**AI picture enhancement** is PushFPS's feature of that name, inside the game: a model of NVIDIA's goes
over every frame before frames are made in between. It runs on NVIDIA RTX cards, in 64-bit games, and
uses the model's file that an installed [PushFPS](https://github.com/DosukaSOL/PushFPS) already has on
your PC; PushFPS Native brings no copy of it and downloads nothing
([what is loaded, and how it is checked](docs/AI_PICTURE_ENHANCEMENT.md)). It costs frames, more the
larger the picture the model works at.

Esc closes the menu. While it is open, the game gets no mouse or keyboard input. Settings are stored per
game in `%LOCALAPPDATA%\PushFPS Native\games\` and can also be changed in the app, also while the game runs.
Every game has its own settings and its own log, also when two games' programs have the same file name
([which file is which game's](docs/GAME_FILES.md)).

## Recording

The menu's modifiers with **R** record (Ctrl+Shift+R unless you changed the menu key), **S** saves the
instant replay, **C** makes a comparison clip and **M** sets a marker; the Recording tab has buttons for
each. Videos go to Videos\PushFPS Native (the app can choose another folder) as MP4 (H.264, or HEVC where
the graphics card encodes it), with the game's own sound (only what the game plays, never other programs;
Windows 10 version 2004 or newer) and, if you want, the microphone as a second track. They show the game
as you see it, made frames, sharpening and colour included, never the menu.

- **Comparison clips** put the game's own frames, at the game's own frame rate, beside PushFPS Native's,
  labelled with both frame rates (or without labels): split down the middle, side by side, two halves of
  a 9:16 video for TikTok, Shorts and Reels, or a line that sweeps across and back. The settings come up
  before a clip starts: layout, length, size and picture quality up to near lossless.
- **Instant replay** records all the time into short pieces on your drive (in PushFPS Native's own
  folder) and joins the newest into one video when you save. Turning it off deletes the pieces.
- **Picture quality** from smaller files to near lossless, or the encoder set by hand: a bit rate of your
  own, a constant bit rate, constant quality at a level you choose, the seconds between keyframes, the
  encoder's speed, the sound's bit rate. An encoder that does not take a setting uses its own, and the
  game says so.
- **A long recording in parts**: a new file every so many minutes, or when a file reaches a size. One part
  ends and the next begins with the same frame, so nothing is missing between them.
- A recording stops by itself, and is saved, before the drive is full; the instant replay goes off and
  frees its pieces, and comes back when there is room.
- A recording is written so that it stays playable even if the game crashes, and is made a standard MP4
  when it stops. "Saved" is only said of a file that is there and opens; when a step fails, what was
  recorded is kept and the game tells you its name and why ([how a file is finished](docs/RECORDING.md)).
  A file is never written over: a name that is taken gets "(2)".
- Encoding uses Windows' Media Foundation: your graphics card's encoder where Windows offers one, else
  Windows' own. Windows "N" editions need the Media Feature Pack for it.
- Videos are SDR, also of a game played in HDR. When a game changes its resolution, a recording goes on in a
  new file at the new size.

## How the frame generation works

For two frames the game made, PushFPS Native builds smaller and smaller copies of both, finds how each
block of the picture moves from the coarsest copy down to the finest, smooths that motion, and then, for
every pixel of a frame in between, picks the motion that both frames agree on best and blends the two
frames along it. Where something appears that one frame cannot see, the other is used. Where a pixel has
stood still for several frames (a HUD), it is kept as it is. A cut to a new scene is not bridged: the new
frame is shown.

- **Adaptive mode** shows frames at a steady rate (your screen's refresh, or a target you set) and makes
  each one for the moment it is shown: a game at 45 FPS on a 120 Hz screen gets 2.7 frames per frame,
  every one on a refresh, where a fixed 2X or 3X would give 90 or an uneven 135.
- **The game's depth** (Direct3D 11): PushFPS Native finds the depth buffer the game draws its scene with
  and copies it beside each frame. Where two motions explain a place equally well, the one that stays on
  one surface wins and the nearer thing stays in front; where something was covered in one frame, the
  frame that saw it counts for more. It needs a depth buffer of the screen's size, so a game that renders
  at a lower resolution, or only through command lists, gets frames made without it.
- **Motion too fast to follow** (a fast turn or a cut, where nothing matches between two frames) shows the
  newer frame, the nearest real frame or a blend of the two: your choice.
- **Lower delay** lets the game start its next frame only once your graphics card has finished the one
  before, so its frames never queue up.

What that means while you play:

- **It adds a little delay**: a made frame can only be shown once the game's next frame exists, so the
  game feels about one of its own frames later. It suits games that already run at 40 FPS or more, and
  Lower delay takes back part of it.
- **With V-Sync pacing** every frame waits for the screen's refresh: with 2X on a 120 Hz screen the game
  runs at up to 60 FPS and 120 frames a second are shown. A frame rate limit at the refresh rate divided
  by the multiplier gives the steadiest picture; the menu has a button for it.
- **With VRR pacing** frames are shown as soon as they are ready, spread evenly over the game's frame time.
  Use it on a G-SYNC or FreeSync screen.
- **Even frame timing** (off unless switched on; with VRR pacing or Adaptive): the frames between two of the
  game's frames are spread from the moment the game's frame arrives plus a short wait that almost every
  frame is ready within, learned while you play, instead of from the moment each one is ready. The gaps
  between frames vary less when your processor or graphics card is uneven; the picture comes a few
  milliseconds later, never more than a quarter of one of the game's frames.
- Very fast movement, thin things moving in front of other things and see-through effects can show small
  errors in the made frames.

## Native HDR

PushFPS Native shows an SDR game on an HDR screen in HDR: the picture is turned into light as an SDR screen
with the chosen gamma would show it, mid tones are shown at **paper white**, and above a knee the
brightness rises smoothly so the game's whitest white reaches the **peak**. The whole colour of a pixel is
scaled together, so hues stay as they were, and no channel passes the peak. A game that already outputs
HDR is shown as it is.

It is PushFPS Native's own SDR to HDR conversion, like Windows' Auto HDR or a graphics driver's HDR
feature in purpose, and it works on every graphics card.

## Safety and privacy

- One file beside one game. Nothing is installed system-wide: no service, no driver, no start-up entry,
  no administrator rights.
- The DLL in your games never connects to the internet. The app's only connection is its own update
  check (once a day, which you can turn off): it downloads only PushFPS Native's own releases from this
  repository, and installs one only when its signature matches the key built into the app and every file
  matches the signed checksums. It never downloads anything made by anyone else. No account, no analytics.
- An update can be taken back: the version before is kept on your PC, the app goes back to it by itself
  when a new version does not start, and *Go back* is in the app's settings
  ([how an update is put in place](docs/UPDATES.md)).
- It writes to `%LOCALAPPDATA%\PushFPS Native` (each game's settings, its log and what it last ran at, the
  replay's pieces, reports you asked for), to
  `%LOCALAPPDATA%\Programs\PushFPS Native` when you install the app, and to your recordings folder.
- Its logs stay on your PC, and they never hold your Windows user name: your own folder
  (`C:\Users\<you>`) is written as `%USERPROFILE%` in every line, so a log you send to someone or post
  with a report does not say who you are.
- It stays out of games with anti-cheat, and anything it cannot handle (an unusual swapchain, a missing
  Windows feature) is left to Windows untouched, so the game still runs.
- Turn it off for a game in its menu or in the app, put an empty file called `pushfps-native.off` beside
  the game, or set the environment variable `PUSHFPS_NATIVE_DISABLE=1`.
- **Remove** in the app takes its file and its two small notes out of the game's folder again, and gives
  a mod it kept its own name back. A change to a game's folder that fails is undone, and one that was
  interrupted is finished or undone the next time; another mod's file is only ever renamed
  ([how it works, and how to take it out by hand](docs/SECURITY_AND_INSTALL_RECOVERY.md)).

More in [SECURITY.md](SECURITY.md), including how to check a download's signature yourself.

## Good to know

- **Overlays** such as Steam's, Discord's or a frame rate counter usually hook into the moment a frame is
  shown, so they draw on PushFPS Native's frames: they stay sharp, and a frame rate counter counts the
  frames shown, made ones included.
- **Games with their own frame generation**: use one or the other, not both.
- **Exclusive full screen** works, but borderless or windowed full screen is what PushFPS Native is made for,
  and VRR pacing needs it.
- **Older libraries.** Direct3D 8 games run through [d3d8to9](https://github.com/crosire/d3d8to9) and
  Direct3D 9 games through Windows' Direct3D 9 on 12, both inside the game, so a very old game's own
  quirks with them can show. OpenGL and Vulkan games share their frames with PushFPS Native on the
  graphics card when the driver allows it, and otherwise through the processor, which costs more at high
  resolutions.
- If a game does not start, or looks wrong, switch PushFPS Native off for it or remove it in the app
  (neither starts the game), and tell us which game it was: **Write a report** on the game's page makes
  the text file to send. The log for that game is in `%LOCALAPPDATA%\PushFPS Native\logs\`.
- **Where it has run.** Every build runs all of it on Windows' software renderer, with no graphics card,
  and it has been tested on the [graphics cards above](#tested-graphics-cards).
  [What has run where](docs/COMPATIBILITY_MATRIX.md),
  [what was measured](docs/PERFORMANCE_RESULTS.md), [what is not built yet](docs/ROADMAP.md).

## Building from source

Visual Studio 2022 with the C++ workload and the Windows SDK, and CMake 3.24 or newer:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
cmake -S . -B build32 -G "Visual Studio 17 2022" -A Win32
cmake --build build32 --config Release
```

`build\Release\pushfps-native.dll` (64-bit) and `build32\Release\pushfps-native.dll` (32-bit) are PushFPS
Native, one DLL for every library; `build\launcher\Release\PushFPS Native.exe` is the app, which expects
them beside it as `pushfps-native-dxgi.dll` and `pushfps-native-x86.dll`. The tests are in `tests/`: the
frame generation's plain C++ reference against true in-between frames of drawn scenes, and small test
games for every library that run through PushFPS Native on Windows' software renderer (WARP) and Mesa's
software Vulkan, where the graphics card's frames are compared with the reference.
[The CI workflow](.github/workflows/build.yml) runs all of it.

## Credits and licence

PushFPS Native is made by [DosukaSOL](https://x.com/DosukaSOL) and is free software under the
[GNU General Public License 3.0](LICENSE). It uses [Dear ImGui](https://github.com/ocornut/imgui) (MIT),
[MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-clause), [d3d8to9](https://github.com/crosire/d3d8to9)
(BSD 2-clause) and the [Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) (Apache 2.0); see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
