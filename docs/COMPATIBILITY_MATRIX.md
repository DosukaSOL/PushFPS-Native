# What PushFPS Native has run on

This page says where PushFPS Native has actually run, and where it has not. "Compiles for" and "has run
on" are different things, and only the second is written as a result here.

What is written here comes from three places:

- **The build machine** (GitHub's Windows Server 2022 runner): no graphics card. Direct3D runs on WARP,
  Windows' software renderer; Vulkan on Mesa's lavapipe; video is encoded by Windows' own software
  encoder. Every commit runs the whole of [the build](../.github/workflows/build.yml) there.
- **Six graphics cards, on the word of the project's owner** (7 December 2026): NVIDIA GeForce RTX 5090,
  RTX 5070, RTX 4080, RTX 4070 and RTX 2080, and AMD Radeon RX 9070 XT. He reports that everything was
  tested on them. No detail came with the report: not the games, not which graphics library each game
  uses, not the version of PushFPS Native, not the Windows versions or the screens, and no measured
  number. "Tested (the owner's word)" below means exactly this. It is a list of cards PushFPS Native has
  been used on, not a ranking of how fast it is on them.
- **One session with notes**, before that: an RTX 50 card, one Direct3D 12 game that has DLSS of its own,
  at 4K, with test build 1.1.90. What was seen there is in the last section.

No Intel card, no GTX card, no RTX 30 card and no Radeon older than RX 9000 has run it as far as this
project knows. Whether an HDR screen, a VRR screen or a second screen was among the owner's tests was not
said.

## By graphics library

The owner's report names cards, not games, so which of these libraries his tests went through is not on
record. "No report" means that no report names a game of that kind; it does not mean that one failed.

| The game uses | Build machine | A real card | Notes |
|---|---|---|---|
| Direct3D 12, 64-bit | runs, frames checked against the reference | one game on an RTX 50 card (the session with notes) | |
| Direct3D 11, 64-bit and 32-bit | runs, frames checked; the game's depth used | no report | |
| Direct3D 10 | runs, frames checked | no report | On WARP the frames are handed over on the processor: Windows' software renderer opens no keyed-mutex texture of Direct3D 11's. **No report says the keyed-mutex path, which a real card takes, has run.** |
| Direct3D 9 (through Windows' Direct3D 9 on 12) | runs, frames checked, a Reset | no report | Needs Windows 10 version 2004 or newer. 16-bit back buffer formats are in no test |
| Direct3D 8 (through d3d8to9) | runs, frames checked | no report | |
| OpenGL | runs, frames checked | no report | On WARP the frames are read back on the processor (`glReadPixels`). **No report says the shared path (`WGL_NV_DX_interop2`) has run.** |
| Vulkan | runs on lavapipe, frames checked | no report | Whether a run shared its frames on the card or copied them is in that run's log. No report names a game on an NVIDIA, AMD or Intel Vulkan driver |

## By what it does

| | Build machine | A real card |
|---|---|---|
| Frame generation 2X, 3X, 4X | the card's frames against the plain C++ reference and against the true frame of a drawn scene | tested on the six cards (the owner's word). In the session with notes it ran in one game, and small faults round a character's head in fast turns were seen |
| Adaptive frame generation | the schedule's rules; the presenter's adaptive loop is not run by the build | tested (the owner's word); no report judges it |
| The game's depth (Direct3D 11) | found and used in the test game | no report names a Direct3D 11 game |
| Native HDR | the maths against its reference in unit tests; pictures on an SDR target | no report says an HDR screen was used |
| AI picture enhancement (NVIDIA RTX cards only) | with stand-ins for NVIDIA's two files (the path, the controls, every fault) | tested on the five RTX cards (the owner's word); whether the picture is steady now and what it costs there was not said. The session with notes: see below |
| Recording, instant replay, comparison clips | recorded with Windows' software encoder, every file decoded and compared with the scene | tested on the six cards (the owner's word); **no report says which of the encoder's settings were asked of which card's encoder** |
| The in-game menu | photographed | used |
| The app: finding games | pretend records of every store, beside things that are not games | tested (the owner's word); **no report says which stores' games it found** |
| Optimise this game | a test game's session read back and a proposal taken | tested (the owner's word); no report judges a proposal |
| The app's own update, and going back | on a real folder with unsigned stand-in files | **no test and no report has played a whole update from GitHub** (its files need the release key's signature) |
| Installing beside a game, removing, recovering | every step broken in turn | used |

## By hardware and Windows

| | Has it run? |
|---|---|
| NVIDIA GeForce RTX 50 | RTX 5090 and RTX 5070: tested (the owner's word, 7 December 2026) |
| NVIDIA GeForce RTX 40 | RTX 4080 and RTX 4070: tested (the owner's word) |
| NVIDIA GeForce RTX 30 | no report |
| NVIDIA GeForce RTX 20 | RTX 2080: tested (the owner's word) |
| NVIDIA GeForce GTX | no report |
| AMD Radeon RX 9000 | RX 9070 XT: tested (the owner's word) |
| AMD Radeon RX 7000 and older | no report |
| Intel Arc, Intel integrated | no report |
| Windows Server 2022 (the build machine) | yes |
| Windows 10, Windows 11 | yes; which Windows each PC had was not recorded |
| HDR screen, VRR screen, two screens, 240 Hz | not said |
| A laptop with two graphics cards | no report |

PushFPS Native needs a graphics card that runs Direct3D 11 with compute shaders. That is a statement of
what it asks for, read from its code. It is not a list of cards it was tested on: the table above is.
A card is added to that table from the owner or from a report, and never with a number nobody measured.

## What was seen in the session with notes

One session by the project's owner, test build 1.1.90:

- Frame generation worked; in fast turns a character's head sometimes showed faults.
- AI picture enhancement ran. Without the motion between frames the picture was unsteady, and with the
  model working at 4K the frame rate fell from about 200 to about 70. NVIDIA's file faulted when its core
  was stopped at the end.
- The app and the menu were used; both were found hard to read, and folding was missed.

What changed because of it: the model is given the motion between frames; its core is never stopped in a
real game; the menu and the app were rebuilt as cards that fold. The owner's report of 7 December 2026
came after these changes and without notes: **what became of the faults round a head, of the unsteady
enhanced picture and of its cost is not on record.**

## Adding a row

If you run PushFPS Native on something that is not here, *Write a report* on the game's page in the app
makes a text file with the card, the screen, what the game uses and the end of the logs, without your
name or your folders. Send it with a sentence on what you saw to the project's
[issues](https://github.com/DosukaSOL/PushFPS-Native/issues). A row is added from a report, never from a
guess.
