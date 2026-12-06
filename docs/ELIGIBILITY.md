# Where PushFPS Native works, and where it does nothing

PushFPS Native is for single-player games without anti-cheat. This page says how it decides, in the app
before it installs and in the game every time the game starts, and what it cannot do.

The rule behind everything here: **what could not be checked is not taken for safe, and what does not fit
does nothing.** The code is `src/core/Eligibility.h` (the classes), `src/core/InstallIdentity.h` (is this
the copy the app installed, for this program?), `src/core/AntiCheat.h` (the names of anti-cheats),
`src/core/SteamInfo.h` (Steam's record of a game) and `src/hooks/Hooks.cpp` `allowed()` (the order in which
the DLL asks). The tests are `tests/unit/EligibilityTests.cpp` and the build's steps "PushFPS Native does
nothing where it should not" and "Steam's record of a game".

## What it cannot do

- It cannot make a game safe to play online. Nothing here is a promise that an account will not be banned.
- It cannot keep a game offline. Where it asks for your word that you play offline, the word is yours.
- It cannot know every anti-cheat or every game. Its lists are names it has been told about.
- A DLL that is loaded and does nothing is still loaded. An anti-cheat can notice a file it does not know,
  whatever that file does. **Before you play a game online, remove PushFPS Native from it** (the app's
  Remove). Switching it off is not removing it.

## The four classes

| Class | When | What happens |
|---|---|---|
| **verified** | Steam's own record of the game on this PC lists single-player, and no online play, no Valve Anti-Cheat and no anti-cheat by name; and no anti-cheat was found beside the game or in it | Installs and works |
| **offline-only** | Steam lists online play beside single-player (multiplayer, online co-op or player-versus-player, cross-platform multiplayer) | Only on your word that you play it offline (the switch under "This game" in the app, `--offline`). The word is written into the record of the installation; without it in the record the DLL does nothing. A notice says "play it offline" every time the game starts |
| **unknown** | Nobody could check: not a Steam game (Epic, GOG, a disc, anything else), or Steam's record of it is missing, cannot be read, or says nothing about how the game is played | Blocked, unless you say that it is a single-player game without anti-cheat that you play offline (the switch under "This game" in the app, `--confirm-single-player`). The word is written into the record; without it the DLL does nothing. A notice says it runs on your word every time the game starts |
| **blocked** | An anti-cheat or online protection was found (a file or folder beside the game or up to three folders above it, a module loaded in the game, the program's own name), or Steam lists Valve Anti-Cheat, an anti-cheat by name, an MMO, or multiplayer without single-player | Not installed, and the DLL does nothing. **Nothing lifts this**: no box, no option, no setting |

Epic's and GOG's own records say nothing about anti-cheat or online play, so games from there are
"unknown". The app names the store when the game's folder shows it; that changes nothing else.

## Asked again, every time the game starts

The DLL does not rely on what the app found when it installed. At every start of the game, before it
does anything:

1. **The off switches**: `PUSHFPS_NATIVE_DISABLE=1`, or a file `pushfps-native.off` beside the game.
2. **Is this the copy the app installed, for this program?** The app's note
   (`pushfps-native-target.txt`) and its record (`pushfps-native-install.ini`) have to be there, readable,
   and fit: the library name the DLL was loaded under, the program's name, the folder, and the DLL's own
   file by its SHA-256. A note that is missing, a record that cannot be read, a program that was renamed,
   a folder that was copied or moved, a file that was replaced or put there by hand: nothing.
3. **An anti-cheat** beside the game or loaded in it: nothing.
4. **Steam's record of the game, read again.** A game that gained Valve Anti-Cheat or online play with an
   update is seen at its next start. A record that cannot be read is tried twice more, and then counts as
   unreadable: the game is "unknown" from then on, whatever it was when PushFPS Native was installed.
5. **Your word**, where the class needs one, from the record of the installation.
6. **Switched off for this game** in its settings.

And while the game runs, every two seconds: **an anti-cheat that is loaded late.** From that moment the
game is shown untouched for the rest of the session: no frames made, no HDR, no menu, no recording, and
nothing in the menu brings them back.

Every "nothing" leaves a line in the game's log (`%LOCALAPPDATA%\PushFPS Native\logs`) that says why and
what to do. The app shows the same reason, with **Remove**.

## The reviewed list

`src/core/TrustedGames.h` can name Steam games that somebody has looked at and found to be single-player
with no online play and no anti-cheat. It is used for one case only: a Steam game whose record cannot be
read on a PC. It never lifts a block, and it is not asked when Steam's record can be read.

**The list is empty.** An entry is added only by a reviewed change to that file whose commit message
says the game and its Steam app number, who looked and when, and what was looked at:

- the store page's categories (single-player; none of multiplayer, co-op, PvP, MMO, cross-platform
  multiplayer, Valve Anti-Cheat);
- the game's folder after installing it: no anti-cheat's files or folders;
- the game's licence and store page: no anti-cheat named;
- the game itself: no online mode in its menus.

When in doubt the game stays off the list. The player can still give their own word in the app.

## For other programs: `--check --json`

`"PushFPS Native.exe" --check <game.exe> --json` gives, among the rest: `class` (`verified`,
`offline-only`, `unknown`, `blocked`), `classReason`, `needs` (the word still missing: `""`, `"offline"`
or `"single-player"`), `playsOffline` and `singlePlayer` (the words in the record), `store`. Its `code`
(also the exit code) is 3 for blocked, 8 where `--install` needs `--offline`, 13 where it needs
`--confirm-single-player`, 0 where it needs neither. A program that offers PushFPS Native to its users
shows a game as fit only for code 0, and passes `--offline` or `--confirm-single-player` only after the
person has said so themselves.
