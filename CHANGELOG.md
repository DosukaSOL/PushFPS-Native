# Changes

What changed in each release, newest first. The full notes of a release are in
`packaging/release-notes/`.

## After 1.2.0

- **Even frame timing** (in the game's menu and in the app, off unless switched on): with VRR pacing or
  Adaptive, the frames between two of the game's frames are spread from the moment the game's frame
  arrives plus a short learned wait, instead of from the moment each one is ready, so the gaps between
  frames vary less when the processor or the graphics card is uneven. The idea is the "pair phase" of the
  engine PushFPS is built on, written here for a game's own frames. Settings key `EvenTiming`.
- The build checks that every block of constants handed to a shader lies in memory as the shader's
  constant buffer reads it (`scripts/check_constant_layout.py`).
- The graphics cards PushFPS Native has been tested on are listed in the README, on the website and in
  `docs/COMPATIBILITY_MATRIX.md`: GeForce RTX 5090, RTX 5070, RTX 4080, RTX 4070 and RTX 2080, and Radeon
  RX 9070 XT. Documents only; the program is 1.2.0's.

## 1.2.0

**The app**
- Finds the games on this PC by itself, from the stores' own records (Steam, Epic Games, GOG, Ubisoft
  Connect, the EA app) and from installed programs laid out as a game engine lays a game out. Only games.
  A game's name is red while PushFPS Native is not in it and green when it is.
- Rebuilt: games at the left, the chosen game's settings at the right as cards that fold.
- **Optimise this game**: reads this PC and what the game really ran at in its last session, and proposes
  PushFPS Native's settings for it. Nothing changes until you say so; Undo puts it back.
- **In the game: the last session**: what the game ran at, measured inside it.
- **Share these settings**: a game's settings as a few lines of text to give to someone, or to take from
  someone after seeing every change.
- **Write a report**: one text file about a game for whoever helps you, without your name or your folders.
- Switch off, Repair and Remove work without starting the game.
- An update can be taken back, and the app goes back by itself when a new version does not start.

**In the game**
- The menu is one page of cards that fold.
- **AI picture enhancement** (NVIDIA RTX cards, 64-bit games, with PushFPS installed): NVIDIA's model over
  every frame, with PushFPS's controls. Off unless switched on.
- Every game has its own settings file and log, also two games whose programs have the same name.

**Recording**
- The encoder set by hand: near lossless, constant quality, a bit rate of your own, keyframes, speed,
  the sound's bit rate.
- A long recording in parts, with no frame missing between them.
- Comparison clips with or without labels; their settings come up before a clip starts.
- A recording is called saved only when the file is there and opens; it stops by itself, and is saved,
  before the drive is full.

**Safety and robustness**
- PushFPS Native works only where its app installed it, and a game nobody could check needs your word.
- Installing beside a game, removing and updating are transactions: a step that fails is undone.
- Nothing is loaded while Windows loads the game's libraries.
- A resize is all or nothing; a failed hand-over of a frame is contained; every wait has an end.
- The swapchain a game gets answers as Windows' own does, held against it call by call in the build.
- Logs never hold the Windows user's name.

## 1.1.0

Direct3D 8, 9 and 10, OpenGL and Vulkan, 32-bit games. Adaptive frame generation, the game's depth
(Direct3D 11), Lower delay. Recording, instant replay and comparison clips. The app installs and updates
itself with signed updates.

## 1.0.1

`--check --json` for PushFPS's Native mode.

## 1.0.0

Frame generation 2X to 4X, Native HDR, sharpening and the in-game menu for Direct3D 11 and 12 games.
