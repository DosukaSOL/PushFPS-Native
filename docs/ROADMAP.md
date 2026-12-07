# What is not built, and what each thing waits for

This is the work that is planned or was looked at and is not in a release. "Waits for" is what has to
exist before it can be built without guessing. Nothing here is behind a switch in the released program:
there is no half-built feature in it.

## Picture

| What | Status | Waits for |
|---|---|---|
| Faults round a character in fast turns (seen on a real card: the head of a followed character while the background passes quickly) | Not built. The same fault was studied in PushFPS on captured frames: four ways of mending the made frame were measured and each made the picture worse somewhere else | Frames from real games with the true frame between them, to measure a change on; a graphics card to see it on. For Direct3D 11 games the game's depth already tells a character from the background, which is the most likely way in |
| A crosshair, a HUD, subtitles kept apart from the moving picture | Partly there: pixels that stand still for several frames are kept real. A crosshair that changes colour or size, and subtitles over a fast picture, are not handled | The rules PushFPS uses for a capture (a crosshair and a subtitle band found by what stands while the picture moves) brought over to a game's frames, and a real game to see them on. Off by default when it comes |
| The game's depth in Direct3D 12 and Vulkan games | Not built. Direct3D 11 only | Finding the depth buffer a Direct3D 12 or Vulkan game draws with, which those libraries do not hand out; it will work for some games and not others |
| Native HDR checked against reference patterns on an HDR screen | The maths is tested against its reference; nobody has measured the light a screen gives | An HDR screen and a meter, or at least a person with a calibrated screen |

## Recording

| What | Status | Waits for |
|---|---|---|
| HDR video (HDR10, 10-bit HEVC) | Not built. Videos are SDR, also of a game played in HDR, and are never called HDR | A graphics card's 10-bit encoder to test on; players to check the files in |
| AV1 | Not built | A card whose encoder Windows offers for AV1 |
| A vertical copy beside a wide recording; MKV | Not built | Nothing but the work; a second encoder at once needs a card to test on |

## The app

| What | Status | Waits for |
|---|---|---|
| Changing a game's own graphics options from "Optimise this game" | Not built on purpose. It proposes PushFPS Native's settings and gives advice for the game's own | Knowledge of each game's settings files; written blind it could break a game's settings |
| Games from the Xbox app and itch.io in the list | Not found by themselves; "Add a game" takes them | Their records read on a real PC |
| A list of games tested on real hardware, shown in the app | The list is empty, and no game is called verified from a guess | Reports from real PCs (`docs/COMPATIBILITY_MATRIX.md`) |
| A page of measured results per card | `docs/PERFORMANCE_RESULTS.md` holds what was measured: one observation on a real card. The cards it was tested on (`docs/COMPATIBILITY_MATRIX.md`) came without numbers | Measurements |

## Research, not started

- A history of earlier frames used to fill what two frames cannot see.
- Scheduling that takes back more of the delay frame generation adds. No "negative delay" is promised.
- Ultrawide and mixed HDR/SDR screens, more than one screen.
- Working together with other mods and overlays, checked one by one.
- Reading Windows' own crash records to explain a game that did not start (on the PC, with consent).

## What will not be built

- Anything that gets past an anti-cheat, or an override for the anti-cheat guard.
- Any download of somebody else's component, and any network code in the file that sits in a game.
- A vendor's SDK or model in the package.
