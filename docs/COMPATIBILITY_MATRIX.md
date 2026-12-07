# What PushFPS Native has run on

This page says where PushFPS Native has actually run, and where it has not. "Compiles for" and "has run
on" are different things, and only the second is written as a result here.

There are two places it has run:

- **The build machine** (GitHub's Windows Server 2022 runner): no graphics card. Direct3D runs on WARP,
  Windows' software renderer; Vulkan on Mesa's lavapipe; video is encoded by Windows' own software
  encoder. Every commit runs the whole of [the build](../.github/workflows/build.yml) there.
- **One PC with a graphics card**: an RTX 50 card, one Direct3D 12 game that has DLSS of its own, at 4K,
  with test build 1.1.90. What was seen there is in the last section.

Nothing else. No AMD card, no Intel card, no RTX 20, 30 or 40 card, no HDR screen, no VRR screen and no
second screen has run it as far as this project knows.

## By graphics library

| The game uses | Build machine | A real card | Notes |
|---|---|---|---|
| Direct3D 12, 64-bit | runs, frames checked against the reference | one game on an RTX 50 card | |
| Direct3D 11, 64-bit and 32-bit | runs, frames checked; the game's depth used | not run | |
| Direct3D 10 | runs, frames checked | not run | On WARP the frames are handed over on the processor: Windows' software renderer opens no keyed-mutex texture of Direct3D 11's. **The keyed-mutex path, which a real card takes, has run nowhere.** |
| Direct3D 9 (through Windows' Direct3D 9 on 12) | runs, frames checked, a Reset | not run | Needs Windows 10 version 2004 or newer. 16-bit back buffer formats are in no test |
| Direct3D 8 (through d3d8to9) | runs, frames checked | not run | |
| OpenGL | runs, frames checked | not run | On WARP the frames are read back on the processor (`glReadPixels`). **The shared path (`WGL_NV_DX_interop2`) has run nowhere.** |
| Vulkan | runs on lavapipe, frames checked | not run | Whether a run shared its frames on the card or copied them is in that run's log. No NVIDIA, AMD or Intel Vulkan driver has run it |

## By what it does

| | Build machine | A real card |
|---|---|---|
| Frame generation 2X, 3X, 4X | the card's frames against the plain C++ reference and against the true frame of a drawn scene | ran in one game; small faults round a character's head in fast turns were seen |
| Adaptive frame generation | the schedule's rules; the presenter's adaptive loop is not run by the build | not judged |
| The game's depth (Direct3D 11) | found and used in the test game | not run |
| Native HDR | the maths against its reference in unit tests; pictures on an SDR target | not seen on an HDR screen |
| AI picture enhancement | with stand-ins for NVIDIA's two files (the path, the controls, every fault) | ran once with NVIDIA's own files: see below |
| Recording, instant replay, comparison clips | recorded with Windows' software encoder, every file decoded and compared with the scene | a comparison clip was made; **no graphics card's encoder has been asked for the new encoder settings** |
| The in-game menu | photographed | used |
| The app: finding games | pretend records of every store, beside things that are not games | **no real store's record has been read by it** |
| Optimise this game | a test game's session read back and a proposal taken | no proposal has been judged on a real card |
| The app's own update, and going back | on a real folder with unsigned stand-in files | **a whole update from GitHub has been played by no test** (its files need the release key's signature) |
| Installing beside a game, removing, recovering | every step broken in turn | used on one game |

## By hardware and Windows

| | Has it run? |
|---|---|
| NVIDIA RTX 50 | one card, one game |
| NVIDIA RTX 20, 30, 40, GTX | no |
| AMD Radeon (any) | no |
| Intel Arc, Intel integrated | no |
| Windows Server 2022 (the build machine) | yes |
| Windows 10, Windows 11 | one PC; which Windows it had was not recorded |
| HDR screen, VRR screen, two screens, 240 Hz | no |
| A laptop with two graphics cards | no |

PushFPS Native needs a graphics card that runs Direct3D 11 with compute shaders. That is a statement of
what it asks for, read from its code. It is not a list of cards it was tested on: the table above is.

## What was seen on the real card

One session by the project's owner, test build 1.1.90:

- Frame generation worked; in fast turns a character's head sometimes showed faults.
- AI picture enhancement ran. Without the motion between frames the picture was unsteady, and with the
  model working at 4K the frame rate fell from about 200 to about 70. NVIDIA's file faulted when its core
  was stopped at the end.
- The app and the menu were used; both were found hard to read, and folding was missed.

What changed because of it: the model is given the motion between frames; its core is never stopped in a
real game; the menu and the app were rebuilt as cards that fold. **None of those changes has been seen on
a card since.**

## Adding a row

If you run PushFPS Native on something that is not here, *Write a report* on the game's page in the app
makes a text file with the card, the screen, what the game uses and the end of the logs, without your
name or your folders. Send it with a sentence on what you saw to the project's
[issues](https://github.com/DosukaSOL/PushFPS-Native/issues). A row is added from a report, never from a
guess.
