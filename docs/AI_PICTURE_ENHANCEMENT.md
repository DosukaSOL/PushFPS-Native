# AI picture enhancement

What it is, what it loads, what PushFPS Native's own part is, how it fails, and what has and has not been run.
Written for whoever changes it next.

## What it is

A neural model goes over every frame the game makes and re-lights it: light, materials and skin. The model is
NVIDIA's. It lives in one file of NVIDIA's, `nvngx_dlssnr.dll`, and runs on NVIDIA RTX graphics cards.

PushFPS has had this for capture cards and videos under the same name. In PushFPS Native it runs inside the
game: on each of the game's frames, before frames are made in between, before Native HDR, sharpening and the
menu. Off unless switched on. 64-bit games only (NVIDIA's files exist for 64-bit programs only). Games that
send their own HDR picture are shown as they are for now; with Native HDR (an SDR game shown in HDR) it works,
because the enhancement happens on the SDR picture.

## What is PushFPS Native's and what is NVIDIA's

PushFPS Native has no neural network of its own, and neither has any other tool that offers this: every one
of them runs NVIDIA's model. PushFPS Native's part is everything around it, and all of it is written here:

| Part | Where |
|---|---|
| The rules, with no graphics card and no Windows: the controls and their ranges, the size the model works at, which copy of the file a card gets, the picture maths (encoding for the model, decoding its answer, shaping and laying the change over the frame) | `src/enhance/EnhanceRules.h`, tests `tests/unit/EnhanceTests.cpp` |
| The same maths on the graphics card | `src/shaders/enh_encode.hlsl`, `enh_decode.hlsl`, `enh_compose.hlsl` (statement for statement the header: change both together) |
| Finding the two files, deciding whether they may be loaded, every call into them (each one guarded) | `src/enhance/NgxRuntime.h/.cpp`, the interface in PushFPS Native's own words in `src/enhance/NgxAbi.h` |
| The frame's path: the presenter's passes, the worker thread that owns every call into NVIDIA's files, the two devices sharing pictures, the deadline | `src/enhance/Enhancer.h/.cpp` |
| In the engine: `picture(slot)` is what is shown and what frames are made from; the game's own frame stays in its texture | `src/engine/Engine.cpp` (`process`, `show`) |
| The menu's tab, the app's row, the settings | `src/engine/Ui.cpp` `tabEnhance`, `launcher/Main.cpp`, `src/core/Settings.h` |

PushFPS Native includes no header of NVIDIA's, links no library of NVIDIA's and ships no file of NVIDIA's.
`NgxAbi.h` declares, in its own words, the few exported functions and parameter names it calls.

## The files it uses, and where they come from

**PushFPS Native downloads nothing and brings no copy of the model.** It uses files that are already on the PC:

1. **The model's file** from an installed PushFPS (`%LOCALAPPDATA%\Programs\PushFPS`, or wherever the copy of
   the app inside PushFPS's folder noted it: `pushfps-folder.txt` in PushFPS Native's data folder):
   - `runtime\experimental\nr-original\nvngx_dlssnr.dll`: NVIDIA's own file, with NVIDIA's signature. For
     RTX 50. Part of PushFPS's normal install.
   - `runtime\experimental\nr-ampere\nvngx_dlssnr.dll`: a copy re-targeted by the community so that RTX 20, 30
     and 40 run it. It carries no signature. PushFPS installs it only when its user says yes to the
     "experimental extras".
2. **The driver's NGX core**, `_nvngx.dll`, where the graphics driver's registry entry says it is
   (`HKLM\System\CurrentControlSet\Services\nvlddmkm\NGXCore`, `NGXPath`), or the one already loaded in the game.
3. `nvapi64.dll` from System32, kept loaded (the model's file lets go of it when it stops; unloading the
   driver's library under a running game is a risk with nothing to gain).

Which copy a card gets is `chooseRuntime`: RTX 50 takes NVIDIA's original when it is there and signed, every
other RTX card (and an RTX 50 without the original) the cross-generation copy. Other cards get nothing: GTX,
professional and future cards are not guessed at.

### What may be loaded into the game

A file loaded into the game runs with the game's rights, so:

- NVIDIA's original: only with a valid signature whose signer is NVIDIA Corporation. Windows is asked
  (`WinVerifyTrust`) with nothing fetched from the network. The file is held open from that check until it is
  loaded, so that what was checked is what is loaded.
- The driver's core: with NVIDIA's signature (held the same way), or from Windows' own folders, which only an
  administrator can write to.
- The cross-generation copy: it has nobody's signature, so there is nothing to check it against. It is taken
  only from the installed PushFPS's own folder, its SHA-256 is written to the game's log, and **it is never
  loaded into a game that runs with administrator rights**: PushFPS's folder can be written without them, and
  a file from there would then run with more rights than whoever put it there. The menu says so.
- Test mode's stand-ins (below) are loaded only into the build's own test games (by their names): no setting
  of the environment makes a real game load a file from a folder it names.

Whether using NVIDIA's file this way, or the community's copy at all, is within NVIDIA's licence is not for
this document to say; PushFPS's installer treats the copy as an "experimental extra" for that reason, and
PushFPS Native follows it: it uses what the user chose to install there, and nothing else.

## How the model is called

Read from PushFPS's own engine (which runs this on the owner's card) and from the open-source tools that do
the same in games; written here as PushFPS Native's own code.

- The model's file exports `NVSDK_NGX_D3D12_Init_Ext`, `CreateFeature`, `EvaluateFeature`, `ReleaseFeature`,
  `Shutdown1`. The feature's number is 18. It starts for one application number only.
- **It asks who called it.** Every call is refused unless the caller's file name says `nvngx.dll`. PushFPS
  Native answers that one question, for its own part of the program only: while the feature exists, the model
  file's own import of `GetModuleFileNameW` points at a function that answers `nvngx.dll` when asked about
  PushFPS Native's module and passes every other question to Windows. Nothing outside that one file is
  changed, and it is put back before the files are let go. (`NgxRuntime::shim`.) No file is modified on disk,
  no graphics card is pretended, nothing of the driver is changed.
- The parameters travel in a block that must come from NVIDIA's own core (`Init_ProjectID`,
  `AllocateParameters`); a block made by anyone else is refused. The core is started for PushFPS Native's own
  Direct3D 12 device, under an identifier of its own.
- When the feature is made: the sizes, the model inside the file (`renderPreset`), and a callback the model
  asks for the size ratio (answer: 1). Every frame: the encoded picture, a texture for the answer, the motion
  (below), zero depth (a finished frame has none), the model's own tone and structure strengths, and whether
  the picture has anything to do with the one before.
- **The core is never stopped by PushFPS Native in a real game.** It is the graphics driver's own part, and a
  game with DLSS of its own uses the very same one in the same program. What is PushFPS Native's own is given
  back in order (the feature, the model, the parameter block); the core stays started for PushFPS Native's
  Direct3D 12 device, and that device is kept for as long as the game runs and used again when the picture
  is set up anew (`NgxRuntime::keptDevice`, `stop`). Why: the one run on a real card (below) ended with a
  fault inside NVIDIA's file when the core was stopped as the game closed. The build's stand-ins are still
  stopped in full, so each test starts from nothing.

## The motion the model is given

The model keeps a history of the pictures before, and has to be told where each place of the picture was a
frame ago. PushFPS gives it the motion between frames (optical flow); so does PushFPS Native. The first
test build (1.1.90) gave none, with the history on: the model then laid earlier pictures over the new one
where they no longer belonged, which fits the unsteady picture the first run on a real card showed.

- The motion is the frame generation's own: `FgPipeline::analyze` on **the game's own two frames** (not on
  enhanced pictures: the model needs the motion before it has made the newer picture). Its backward field
  (from the newer frame to the older, one vector a block of 16 pixels) is read at each of the model's pixels
  and brought to the model's own pixels: `enhance::motionFor` in `EnhanceRules.h`, the same statements in
  `enh_motion.hlsl`. The model's motion scale is 1.
- With frame generation off only that backward field is worked out in full (`backwardOnly`).
- No frame before (the first frame, after a pause or a resize), or a pair that is a new scene: no motion, and
  the model starts its history anew. That a pair was a new scene is read from the graphics card without
  waiting for it, so the fresh start comes one frame late (`FgPipeline::cutBefore`).
- Frames made between two enhanced pictures use the motion of the game's own two frames and take their
  colours from the enhanced pictures.

## The frame's path

```
game's frame (texture `slot`)
  └ (the motion between this frame and the one before: the frame generation's analysis, above)
  └ enh_encode   Direct3D 11: the frame at the model's size, linear (Low) and encoded for the model (Proxy)
  └ enh_motion   the motion at the model's size
  └ copy both into textures shared with Direct3D 12, signal "given"
        worker:  copy into the model's own textures → the model → copy its answer back, signal "answered"
  └ wait for "answered" with a deadline (4 s for the first three frames, then 1 s)
  └ enh_decode   what the model changed, at its size (its answer minus its input, back in the picture's light)
  └ enh_compose  that change brought to the frame's size along the frame's own edges, shaped by the
                 controls, laid over the frame → the enhanced picture of `slot`
```

One enhanced picture is kept for each of the engine's three frame textures, so the picture of the frame held
for the next pair is still there when frames are made between the two. No frames are made between an enhanced
picture and one that is not (the moment the feature starts or stops).

The model works at up to 1080 lines by default (1440, or the game's own size, by choice): its cost grows with
the picture, and its change is brought back to the full-size frame along the frame's own edges, so the game's
own sharpness stays.

## What it costs, and what is done about it

Every frame waits for three short pieces of work on two devices: Direct3D 11 (encode), Direct3D 12 (the
model), Direct3D 11 again (decode, compose). Each takes its turn on the graphics card, and a game that keeps
the card busy has work queued ahead of every one of them.

- While the model runs, the engine's Direct3D 11 device is given the highest place among this program's own
  contexts (`IDXGIDevice::SetGPUThreadPriority`), and the model's Direct3D 12 queue is made with high
  priority. Both are priorities inside the game's own program, not over other programs. With the model off
  the engine is scheduled as it always was.
- The log says where the time goes, a second after the model starts and every half minute: the whole time
  on the presenter's thread, how much of it was waiting for the model's answer, and the model's own time on
  the graphics card as the card's clock measured it. The menu shows the same, and says how many times the
  work of "Up to 1080p" a larger size is.

Whether the priorities shorten the wait is **not measured**: no build here has a graphics card.

## How it fails

Nothing here can fail a frame or the game. There are two ways out:

- **It does not start**, and the menu says why (`enhance::Why`): 32-bit game, the game's own HDR, no RTX card,
  no PushFPS, no file for this card, a file without NVIDIA's signature, administrator rights, no driver core,
  or a step of the start that failed (the log has the step and the code).
- **It stops for the session**, and the game's frames are shown as they come: a call into NVIDIA's file
  failed, faulted (every call is guarded: an exception comes back as a failure with its code) or did not
  answer by the deadline.

Every call into NVIDIA's files is made by one thread of its own. If a call never returns, the presenter stops
waiting at the deadline, and when the game closes that thread is given five seconds and then left behind:
the game is never kept from closing. A frame's wait on the presenter is bounded and shorter than the
presenter's own limit for stopping (5 s).

## Controls

PushFPS's, with its ranges, so a look set there is the same look here (settings file keys in
`src/core/Settings.h`): the look (Subtle, Balanced, Strong = the model's tone and detail strengths), strength,
brightening, darkening, colour, shadows / midtones / highlights, hue, the two soft limits, the size the model
works at, and on RTX 20 to 40 the faster or the fuller model. The split view shows the left half as the game
made it.

## What was run, and what was not

**On the build machine (Windows' software renderer, no NVIDIA card, none of NVIDIA's files):** everything of
PushFPS Native's own, against stand-ins for the two files built by the build itself under their real names
(`tests/games/FakeNgxCore.cpp`, `FakeNgxModel.cpp`). The model's stand-in is no model: its answer is a picture
that can be worked out (`tests/games/FakeModel.h`). What it keeps of the real file is the interface and the
strictness: it refuses a caller that is not `nvngx.dll`, a parameter written with the wrong type, a texture
of the wrong size or kind, a second start, a first frame that does not ask for a fresh start. So the build
checks: loading, the caller's name, every parameter, the two devices sharing pictures, the deadline, and the
pictures themselves pixel by pixel against the reference (`tests/integration/CheckEnhance.cpp`), with frames
made between enhanced pictures (`CheckFrames --enhanced`), at the model's size and at half of it, with every
control in use, with the split view, in a Direct3D 11 and a Direct3D 12 game. And what goes wrong: the feature
that cannot be made, a frame that fails, a fault inside the file, a frame that takes two seconds, a call that
never comes back, the files missing, a 32-bit game, sizes changing every third frame.

The motion: `CheckEnhance --motion` compares the motion given to the model with the reference's
(`motionFor` over `fg::analyze` of the frame and the one before) for the second to fourth frame, and the
stand-in reads back the motion it was handed on its own device, which must be the same values bit for bit.

**On a real card, once** (6 December 2026: an RTX 50 card, a Direct3D 12 game with DLSS of its own,
3840x2160 10-bit, private test build 1.1.90, NVIDIA's original file from an installed PushFPS):
the files were found and accepted, the core started for PushFPS Native's device beside the game's own DLSS
(which went on working, the tester says), the feature was made at 3840x2160, 2560x1440 and 3840x2160 again,
and pictures came out. What was seen: the picture looked unsteady, and the frame rate went from about 200
to about 70. The log shows the model worked at the game's own size, 4K, for the whole session (four
times the work of the default), and that build gave the model no motion. As the game closed, stopping the
core ended in a fault inside NVIDIA's file, which the guard caught.

**Since then** (7 December 2026): the project's owner reports everything tested on five RTX cards (RTX
5090, 5070, 4080, 4070 and 2080; `docs/COMPATIBILITY_MATRIX.md`). The report has no notes: whether the
picture is steady with the motion the model is given now, what it costs at which size, and whether closing
a game is clean with the core left started, are not on record.

**What the build cannot say:** anything about NVIDIA's real model on a real card. Not checked by any build:

- that NVIDIA's file accepts this caller, these parameters and these textures (taken from PushFPS's engine,
  which runs on the owner's card, but this is other code);
- the order of the parameter block's functions (`NgxAbi.h` says how it is kept; a stand-in built by the same
  compiler cannot tell);
- what starting the core for a second device does to a game's own DLSS beyond that one run (the search
  paths and the application number are given to the same core);
- what the model costs in a game at each size, and whether the motion makes the picture steady;
- the signature check against NVIDIA's real files, and the rule for games with administrator rights.

One run is not verification: it stays **unverified on real hardware** until the changed build has been seen
on a card, and nothing a user reads says otherwise.

## Not done

- The game's own HDR pictures.
- A game's own depth and motion vectors for the model (the motion it gets is worked out from the frames).
- The model's region and style options some tools offer.
- Pinning the cross-generation copy by its SHA-256 (the log prints it; with the hash of the copy PushFPS
  ships recorded here, a changed file could be refused).
