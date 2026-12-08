# Each game's own settings and log

PushFPS Native keeps two files per game in `%LOCALAPPDATA%\PushFPS Native`: its settings
(`games\<name>.ini`) and its log (`logs\<name>.log`; the session before is `<name>.old.log`). This
document says which files are which game's. The rules are `src/core/GameProfile.h` (plain C++, tested on
its own); `src/core/Paths.cpp` applies them, in the app and in the game alike.

## Why this changed

Until 1.1 both files were named after the program's file name alone. Two different games whose program
is called `game.exe` (or `Launcher.exe`, or `Game-Win64-Shipping.exe`) shared one file of settings and
one log.

## A game is its program's path

A game is the full, true path of its program: the path Windows gives with every link followed and the
names spelled as the disk has them. Another spelling of the same path (other case, forward slashes, a
link to the folder) is the same game. Paths of any length and in any alphabet work. Sixteen hex digits
made from the path are the game's id (`gameId` in `--check --json`); they are a name, not a secret.

## Which file

| | Settings | Log |
|---|---|---|
| The first game with a program of that name | `games\game.exe.ini` | `logs\game.exe.log` |
| Every further game with a program of that name | `games\game.exe.<8 digits>.ini` | `logs\game.exe.<8 digits>.log` |

The plain file says inside which game it belongs to (`GamePath=`). It becomes a game's when the app
installs PushFPS Native for that game, or when that game first saves a setting.

- **A file an older version wrote** names no game. It becomes the first game's that is installed or
  saves; that game keeps its settings. When the app starts, the games in its list claim theirs in the
  list's order, so a game that was here before keeps what it had when a second one with the same file
  name is added.
- **A second game of the same file name** gets files of its own and starts with the standard settings.
  Nothing is copied from one game to another.
- **A game that was moved** (its folder renamed, or installed again on another drive) is another path.
  It takes its settings with it when there is no doubt whose they were: the plain file, if the game it
  names is gone from its place (what that place had is first kept under that place's own name, so a
  game that comes back finds it); or the one own file of that program name whose game is gone. With
  more than one such file it starts with the standard settings.
- **A drive that is not plugged in, and network paths, are never asked about**: a game there counts as
  still there, and nobody takes its settings. No text in a settings file makes a game open a path on
  another computer.
- A game with files of its own keeps them.

**A log never holds the Windows user's name.** The user's own folder (`C:\Users\<name>`) is in most
paths a log has, its name is the user's name, and a log is what people send or post when something goes
wrong. Every line of a game's log and of the app's `logs\app.log` is written with that folder as
`%USERPROFILE%` (`src/core/Redact.h`, pure; its checks are in `tests/unit/CoreTests.cpp`). A path outside
that folder is written as it is: a game installed on another drive keeps its folder's name in the log.

PushFPS's Native mode writes `games\<exe>.ini` by the program's name and keeps the lines it does not
show. That is the first game's file, as before; `--check --json` says which file is a game's
(`settingsFile`, `logFile`), for a reader that wants the right one for a second game.

## Saving, by the game and by the app at once

- A settings file is replaced whole or not at all (written beside itself, then renamed).
- The game's menu and the app take one lock while they read, change and write a file, so neither loses
  what the other saved in the same moment. The game waits at most a tenth of a second for it (it is on
  the thread that shows frames) and tries again a second later; the app waits two seconds.
- Once a second the game looks whether the app has written its file since, and reads it again: a
  setting changed in the app, and Switch off for this game, reach a running game within a second or
  two. The app does the same for what the game's menu writes.

## How this is tested

- `tests/unit/ProfileTests.cpp` (also under AddressSanitizer and UBSan): the names; every case of the
  choice; a games folder in memory through an older version's file, two games of one name, a moved
  first game, a moved second game, two games gone at once, an unplugged drive, and six games of one name
  installed and saved in random order for sixteen thousand steps, in which no game may ever read
  another's settings. Five deliberate mistakes in the rules are each caught.
- The build (Windows): two copies of the test game under one name in two folders, installed by the app:
  different ids, files and logs; another spelling of a path is the same game; one switched off, the
  other not, each run and its own log read; the second moved, then the first moved; and a settings file
  as 1.1 wrote it, kept by the first game and not given to the second. Every other step of the build
  installs the same test game in dozens of folders and reads each one's own log.

Not tested: the lock under real contention (the app and a game writing at the same instant), and a
running game picking up a change made in the app (the code was read, not run).

## Presets: a game's settings as text, to share

*Share these settings* on a game's page copies the game's settings to the clipboard as a preset, and reads
one that someone gave you (command line: `--export-preset <exe>`, `--import-preset <exe> <file> [--apply]`).
A preset is a few lines of names and numbers:

```
PushFPS Native preset 1
; Game: game.exe
FrameGeneration=2
Sharpen=0.30
...
```

It holds how the game is set to look and run: frame generation (how many frames, fixed or adaptive, what
happens with motion too fast to follow, still pixels, depth, Lower delay), Native HDR's look, the picture
(sharpen, brightness, contrast, saturation) and AI picture enhancement's look.

It never holds, and reading one never changes: whether PushFPS Native is on, the pacing and Even frame timing, the adaptive
target, the frame rate limit and the screen's peak brightness (they are the screen's), whether AI picture
enhancement is on, the menu's keys and size, the readout, anything about recording, and both folders.

A preset is somebody else's text, so reading one is strict (`src/core/Preset.h`,
`tests/unit/PresetTests.cpp`): it must begin with its first line; only the names a preset has are taken,
each a plain decimal number (a switch 0 or 1), each put in its range; every other line changes nothing and
is told; nothing in a preset is a path or is ever run. The app lists every change with the value before
and after, and nothing changes until you take it; *Undo* beside *Optimise this game* puts the settings
back.
