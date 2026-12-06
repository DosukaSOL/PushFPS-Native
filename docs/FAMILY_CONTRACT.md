# What PushFPS's Native mode relies on

PushFPS (and VeyraPushFPS) can bring PushFPS Native along as their *Native mode*: a copy of the app in
`<PushFPS>\native`, driven from PushFPS's own page. Each of them pins one PushFPS Native release by its
SHA-256 and moves that pin when it chooses to; a PushFPS Native release never changes what an installed
PushFPS runs.

This page is the list of what that page uses, so that PushFPS Native keeps it. It was read from PushFPS
4.7.1 (`src/ui/PushNativeMode.cpp`, `include/veyra/ui/PushNativeFiles.h`, `qml/Veyra/PushNativePage.qml`),
which pins PushFPS Native 1.0.1.

## The command line

| Call | Used for |
|---|---|
| `"PushFPS Native.exe" --check <exe> --json` | The game's page. The last output line that begins with `{` is read, and only when its `schema` is 1 |
| `--install <exe> [--keep-other] [--offline]` | Install |
| `--remove <exe>` | Remove |

Exit codes PushFPS has words for: 0 done; 3 anti-cheat or online protection; 4 a 32-bit program; 5 the
folder needs administrator rights (PushFPS then runs the same command elevated); 6 another mod's file is
there (`--keep-other` keeps it); 7 a program of the other architecture in the folder; 8 the game can be
played online too (`--offline` is the player's word). Any other code is shown as "did not work".

Fields of the check PushFPS reads: `schema`, `code`, `dxgi` (`none`, `ours`, `other`), `version`,
`graphics`, `likelySupported`, `antiCheat`, `bySteam`, `steamGame`, `steamInfoRead`, `steamName`,
`onlineToo`, `onlineReason`, `blocker32`.

**Kept:** every one of those fields has its name and its meaning; fields are only ever added (`revision`
counts up). Every exit code above still means what it meant.

## The files

| File | PushFPS | Kept |
|---|---|---|
| `%LOCALAPPDATA%\PushFPS Native\app.ini` | Reads `AcceptedSafetyNotice=1` and the `Game=<path>` lines; when it saves the list it writes exactly those two things again | PushFPS Native keeps nothing else in this file (`src/core/AppList.h`); what is its own is in `app-view.ini` |
| `...\games\<exe>.ini` | Changes one setting by replacing that key's line; every other line stays | The thirteen keys PushFPS writes keep their names and ranges: `Enabled`, `FrameGeneration` (1 to 4), `Pacing`, `HoldStillPixels`, `NativeHDR`, `PaperWhite` (80 to 500), `PeakBrightness` (0, or 200 to 10000), `Highlights`, `Sharpen`, `Saturation` (0 to 2), `FPSLimit` (0, or 20 to 500), `PerformanceOverlay`, `StartupNotice` |
| `<PushFPS>\native\PUSHFPS-NATIVE-VERSION.txt` | Written by PushFPS's installer | A copy with this file beside it, or with `PushFPS.exe` / `VeyraPushFPS.exe` in the folder above, never installs or updates itself |

`tests/unit/FamilyTests.cpp` holds the files' part: the list read and written both ways, PushFPS saving it
again changes nothing, each key in the form PushFPS writes it with the ends of its range, and everything
PushFPS does not know of still in a settings file after PushFPS changed a line. The build's step "What
PushFPS's Native mode relies on" holds the command line's part against the real app.

## What changed since 1.0.1, for whoever moves PushFPS's pin

None of this reaches a PushFPS that still pins 1.0.1. A PushFPS that moves to this version needs three
things on its own side:

1. **Exit code 13: the player's word.** A game nobody could check (not a Steam game whose record says
   single-player) is installed only with `--confirm-single-player`, which stands for the player saying
   that it is a single-player game without anti-cheat and that they play it offline. The check says so
   in `class` (`verified`, `offline-only`, `unknown`, `blocked`) and `needs`. Without a box for that word
   and the switch, PushFPS's page shows "did not work" for such a game.
2. **`settingsFile`.** Two games whose programs have the same file name no longer share
   `games\<exe>.ini`: the second gets a file of its own. The check names the game's file in
   `settingsFile` (and its log in `logFile`); a page that builds the name itself changes the first
   game's settings when the second is shown.
3. **32-bit games** are installed now (code 4 is no longer given for them), and the library is not always
   `dxgi.dll`: `installAs` names it.

Also new and usable from there: `--disable` / `--enable` (switch off without removing), `--repair`,
`--session`, `--optimise`, `enabled`, `needsRepair`, `starterFor` in the check.
