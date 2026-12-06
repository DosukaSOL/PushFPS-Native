# Installing beside a game, and getting back out

What the PushFPS Native app changes in a game's folder, how it makes sure a change that fails or is
interrupted loses nothing, and how to take everything out by hand when the app is not there.

The code is `src/core/InstallTransaction.h` (the steps, with no Windows in them, so every one can be
tested), `launcher/InstallFs.cpp` (the same steps on a real folder) and `launcher/Install.cpp` (what the
app decides before it starts).

## What is put beside a game

| File | What it is |
|---|---|
| `dxgi.dll`, `d3d9.dll`, `d3d8.dll`, `opengl32.dll` or `vulkan-1.dll` (one of them) | PushFPS Native's DLL, the 64-bit or the 32-bit build as the game is, under the name of the graphics library the game loads |
| `pushfps-native-target.txt` | One line: the game's program. The DLL stays out of every other program in the folder |
| `pushfps-native-install.ini` | The app's record of the installation: the library name, the program, the version, the architecture, the SHA-256 of the DLL it put there, and whether another mod was kept (with that mod's SHA-256 at the time) |
| `<name>.chain.dll` (only when you chose to keep another mod) | The other mod's own file, renamed, never changed. PushFPS Native loads it, so both work |

While a change is being made, and only then: `pushfps-native-install.journal` (what is being done, so it
can be finished or undone) and PushFPS Native's own temporary files (`<name>.pushfps-native.tmp`,
`<name>.pushfps-native-old.tmp`, `<name>.pushfps-native-removed.tmp`). Nothing loads a temporary file.

Settings, logs and recordings are not in the game's folder. Removing PushFPS Native from a game keeps them.

## The rule above all others

A file that is not PushFPS Native's own is only ever **renamed**. It is never deleted, never written
over and never written through. Another mod's `dxgi.dll` that you chose to keep is in the game's folder,
byte for byte, under its own name or as `dxgi.chain.dll` at every moment, whatever fails.

PushFPS Native's own file is known by the record (the file's SHA-256 is the one written down). A file
without a record that fits is still taken for PushFPS Native's when Windows' own description of the file
says so: every version before 1.2 installed without a record.

## How an installation is made

1. **Look, change nothing.** The folder's true path (links on the way followed), whether it is a place
   PushFPS Native writes to at all, what is under the library's name now, the anti-cheat and Steam checks,
   the architecture. `--check --json` shows the result, and its `plan` lists every change an installation
   would make, before anything is changed. Keeping another mod needs your word (the switch under "This game" in the app,
   `--keep-other` on the command line).
2. **One copy of the app at a time** for this folder (a lock named after the folder).
3. **Anything half-done comes first**: a journal from an earlier change is finished or undone (below).
4. **Copy** the DLL into the folder under a temporary name, flush it to the disk, and **check** that its
   SHA-256 is the app's own DLL's.
5. **Write the journal**, flushed: what is about to happen, the hashes of every file involved, and the two
   notes as they were and as they will be. Up to here nothing a game could load has changed.
6. **Rename** the other mod's file to `<name>.chain.dll` (if you chose to keep it), or PushFPS Native's
   older file to its temporary name (an update).
7. **Rename** the staged copy to the library's name.
8. **Write** the two notes, then **check everything again**: the file under the library's name has the
   hash, both notes read back as written, the kept mod has its hash under its new name.
9. **Delete** the older file and the journal.

A step that fails after the journal is undone in reverse, each rename checked, and the app says whether
the folder is as it was before. Removal is the same idea: journal, rename PushFPS Native's file away,
give a kept mod its name back, delete the notes, the file and the journal.

## What happens when it is interrupted

The app being closed, a crash or the power going leaves the journal. The next time the app looks at that
game (when it starts, before any install or removal, or with **Repair**):

- An installation whose new file already has the library's name is **finished**: the journal holds the
  two notes as they were to be.
- An installation that had not got that far is **undone**: the other mod's file gets its name back,
  PushFPS Native's staged copy is deleted, the notes are put back as they were.
- A removal that had begun is **finished**; one that had not begun leaves PushFPS Native installed.
- Nothing is decided on a guess. A file that cannot be read at that moment (another program has it open)
  stops the repair, which keeps its journal and tries again next time. A file somebody else put under the
  library's name in between is not touched; the app says so and waits.

While a journal is there, the app does nothing else in that folder.

## Where PushFPS Native does not write

The app refuses, before it changes anything:

- a game on a network share or network drive, or on a disc;
- one of Windows' own folders;
- its own folder;
- a program that is itself a link to another file;
- a folder in which one of the files it would touch is a link or a folder.

A game folder that is reached through a link to a folder (a library moved to another drive with a
junction) is fine: the app works in the real folder.

It does not change a game that is running (a program has the DLL loaded): close the game first.

A folder that needs administrator rights (Program Files): the app asks Windows for them and starts a
second copy of itself with the same request, word for word. That copy checks everything again itself.
Afterwards the first copy looks at the folder: what the folder shows is what it reports.

## When a game does not start, or does not look right

Three ways out, in the app's panel for the game and on its command line. None of them starts the game,
and none needs the game to have started.

| In the app | Command line | What it does | What it touches |
|---|---|---|---|
| **Switch off for this game** / **Switch on again** | `--disable <game.exe>` / `--enable <game.exe>` | PushFPS Native stays beside the game and does nothing in it: Windows shows the game by itself. The quickest way to find out whether PushFPS Native is the reason. | Only the game's settings file in `%LOCALAPPDATA%\PushFPS Native\games` (`Enabled=`). Nothing in the game's folder, so no administrator rights. |
| **Repair** | `--repair <game.exe>` | Finishes or undoes a change that was cut off, and puts PushFPS Native's own file and notes back as the app wrote them. Offered whenever PushFPS Native is beside the game, not only when the app sees something wrong. | The game's folder, through the same steps as an installation. |
| **Remove** | `--remove <game.exe>` | Takes PushFPS Native out and gives a mod it kept its name back: the folder is as it was before. | The game's folder. |

Switching off works whatever state the settings file is in. A file that is not a settings file as
PushFPS Native writes one (damaged, cut off, written over) is copied beside it as `<its name>.damaged`,
and a new file with the standard settings takes its place. The app reads the file back afterwards and
reports what the file says: when it could not be written, it says so, and nothing was switched.
`--check --json` has `"enabled"` (revision 3).

The switch holds from the game's next start. A game that is running takes it within a second or two
(it looks once a second whether the app has written its settings); one that hangs has to be closed.

Every change the app makes is written to `%LOCALAPPDATA%\PushFPS Native\logs\app.log`: the time, the
app's version, what was asked (install, remove, repair, switch off, switch on), the game, the exit code
and the message the person was shown. What happened inside a game is in that game's own log in the same
folder (the log of the session before is kept as `.old.log`). Both stay on the PC.

Not here yet: going back to the version of PushFPS Native that was beside a game before an update (the
app keeps no older copy of its DLL).

## Taking it out by hand

When the app is gone, or will not start. Close the game first.

1. In the game's folder (where the game's `.exe` is), find PushFPS Native's file. It is the one of
   `dxgi.dll`, `d3d9.dll`, `d3d8.dll`, `opengl32.dll`, `vulkan-1.dll` whose **Properties → Details** say
   *Product name: PushFPS Native*. `pushfps-native-install.ini`, if it is there, names it in its `Library=`
   line. **Delete that file.** Leave the others of those names alone: they are another mod's, or the game's.
2. If there is a file `<that name>.chain.dll` (for example `dxgi.chain.dll`), it is the mod you kept.
   **Rename it back** to the name without `.chain` (`dxgi.dll`).
3. **Delete** `pushfps-native-target.txt`, `pushfps-native-install.ini` and, if they are there,
   `pushfps-native-install.journal` and any file ending in `.pushfps-native.tmp`,
   `.pushfps-native-old.tmp` or `.pushfps-native-removed.tmp`.

If a journal is there and a file ending in `.pushfps-native-old.tmp` but no PushFPS Native file under a
library name, an update was interrupted: that temporary file is the older PushFPS Native. Delete it too.

Without deleting anything: an empty file called `pushfps-native.off` beside the game, or the environment
variable `PUSHFPS_NATIVE_DISABLE=1`, switches PushFPS Native off in that game the next time it starts.

Your settings, logs and recordings are in `%LOCALAPPDATA%\PushFPS Native` and in your recordings folder;
delete them if you want them gone.

## How this is tested

- `tests/unit/InstallTests.cpp` runs the steps on a folder in memory, for ten starting situations
  (a first install, keeping a mod, an update with and without a kept mod, an installation from before the
  record existed, the same version again, a mod kept before, three removals). For each: every single file
  operation fails in turn; the program "dies" after every single operation and the repair runs; it dies
  again during every operation of the repair; every pair of operations fails; and six thousand rounds in
  which every operation of the job and of three repairs fails at random. After every single operation the
  other mod's bytes must be under one of its two names, and every run must end with the folder exactly
  as before or the job exactly done. It also runs under AddressSanitizer and UBSan.
- The build (Windows, a real disk) stops the app dead after every file operation of six jobs, and makes
  every operation fail, then runs the app again and compares every file in the folder by its hash; runs
  two copies of the app at the same folder at once; tries to change a folder while the test game is
  running; and tries the places it must refuse.

- The build switches PushFPS Native off and on for a test game from the command line and starts the game
  after each (off: its log says so and no swapchain is taken; on: it is taken again), does the same over
  a settings file filled with noise, holds the settings file open so it cannot be replaced (the app must
  say that nothing was switched), deletes a note and repairs, and reads the app's log for every one of
  those. The app's own window (the three buttons) is not driven by any test: it calls the same functions.

Not tested: the power going off (a process that dies is the nearest the build can do), a virus scanner
holding files open, a disk that fills up or fails, and network drives (refused).

## A report to send to whoever helps you

*If the game does not start, or does not look right* on a game's page has **Write a report** (from a
command prompt: `"PushFPS Native.exe" --report <the game's program>`). It writes one text file into
`%LOCALAPPDATA%\PushFPS Native\reports` and opens it in Notepad:

- the app's version and this PC in a few words (graphics card, processor, memory, main screen),
- what the app finds about the game (the same facts its page shows),
- the game's PushFPS Native settings,
- what the game last ran at, measured inside it,
- the last 200 lines of the game's log and the last 60 of the app's.

It does not hold your Windows user name or your PC's name, the folder a game is in (a path is written as
its last folder and file, also one on another computer or in your own folder; only PushFPS Native's own
files keep their place, which is the same on every PC), or the folder your recordings go to. The app sends it nowhere: you read it, and
you send it yourself if you want to (`src/core/Report.h`, `tests/unit/ReportTests.cpp`; the build writes
one for a game in a folder with a telling name and fails if that name, the build machine's user or its
name, or any whole path is in it).
