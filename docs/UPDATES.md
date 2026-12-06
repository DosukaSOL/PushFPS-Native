# The app's own update: what it does, and the way back

Only an installed PushFPS Native updates itself (the copy in `%LOCALAPPDATA%\Programs\PushFPS Native`).
A copy that PushFPS brought along is PushFPS's to update, and a copy run from a folder you unzipped does
not update at all.

What is downloaded and how it is checked has not changed: GitHub's API for this repository's latest
release, that release's own files, a checksum list signed with the key in the app, every file's SHA-256
against that list. Nothing is installed unless all of it holds (`src/core/UpdateRules.h`).

This page is about what happens in the app's folder afterwards (`src/core/UpdateTransaction.h`,
`launcher/Update.cpp`).

## What is in the app's folder

| | |
|---|---|
| `PushFPS Native.exe`, `pushfps-native-dxgi.dll`, `pushfps-native-x86.dll` | the three programs |
| `previous\` | the version before the last update: the same three programs, and `previous.ini` with their SHA-256 |
| `update\` | a new version's files while they are downloaded and checked, with the signed list they came with |
| `update-state.ini` | the journal: where an update stands |

## An update, step by step

1. Every file is downloaded into `update\` and checked. Nothing of the installation is touched.
2. The running version is copied into `previous\`, each copy read back, and the list written last.
3. The journal says *switching*. Each program in turn: the old file is renamed to `<name>.old`, the new
   one is moved into its place. When a step fails, every program is put back as it was.
4. The journal says *installed*. The old app (still running, its window away) starts the new one and
   waits for its word.
5. The new app opens its window and then checks its own files: both libraries are there, of its own
   version and of their own architecture, and every program is the file the signed list names. Then the
   journal says *healthy*, the old app is told and closes, and `.old` files and `update\` go.
6. `previous\` stays. *Settings, Go back to …* puts that version in place again at any time until the
   next update replaces it.

## When something goes wrong

| What happens | What the app does |
|---|---|
| The download fails, a checksum or the signature is wrong | Nothing was touched. The app says why |
| A file cannot be copied aside, moved or written | Everything is put back as it was. The app says why |
| The power goes while files are being switched | At its next start the app sees the journal and puts every program back from `previous\` |
| The new version does not start, or ends before it ran properly | The old app, which was waiting, puts the version before back and starts it |
| The new version's files are not right (a library missing, the wrong architecture, not the signed file) | It ends, and the old app puts the version before back. With no old app waiting, it goes back itself |
| The new version starts twice without ever running properly | At its third start it goes back to the version before |
| Going back is cut off too | It is taken up again at the next start: a program that is already the one from before is left alone |
| `previous\` is not whole (a file changed or missing) | Nothing is touched, going back is not offered, and the app says that there is nothing to go back to |

After going back, the app says once which version is back and why, Windows' list of apps shows that
version again, and the games that had got the newer version's file get the older one back. The version
that was given up is still offered as an update (the app says that this PC went back from it), and a
newer one will be offered when there is one.

A new version that is still running but has not said in time that it runs well is left alone: a slow start
is not a failed one.

## Getting out by hand

- **The app does not start at all after an update.** Open `%LOCALAPPDATA%\Programs\PushFPS Native\previous`
  and start `PushFPS Native.exe` there. It puts itself and its libraries back and starts from its usual
  place.
- **That folder is not there.** Download PushFPS Native again from its page and start it; *Install* puts
  it over what is there. Your games, settings and logs are not in this folder and are not touched.
- From a command prompt: `"PushFPS Native.exe" --update-state` shows where an update stands,
  `--settle-update` does what a start does (without the window), `--go-back` goes back to the version
  kept.

## What this cannot do

- Between the two renames of one program there is an instant in which that program has no file under its
  name. A power cut in that instant leaves the app unable to start by itself; the way out is the first
  one above.
- `previous\` is the app's own copy of the version that was running, checked against the checksums taken
  when it was copied. It is not checked against a signature again.
- A version that starts and shows its window but misbehaves later is not noticed by any of this: that is
  what *Go back* is for.

## How this is tested

- `tests/unit/UpdateTxTests.cpp` runs the steps on a folder in memory: every operation fails in turn, the
  power is cut at every step, a copy says it went well and wrote something else, and four thousand rounds
  go wrong at random. After the next starts the installation is always one whole version, never a mix and
  never part of a file; a version that never became healthy does not stay.
- The build sets up on a real folder the states an update leaves (a cut-off switch with one library gone
  and one half written, a version that began twice, a damaged journal, nothing kept) and starts the real
  app: in its window, as the app that waits for the new version's word, with the wrong 32-bit library,
  with a library missing, from `previous\` with the app's own program gone.

Not tested: a whole update from GitHub (its files must be signed with the release key, which no test
has), a real power cut, and a virus scanner holding a file while it is switched.
