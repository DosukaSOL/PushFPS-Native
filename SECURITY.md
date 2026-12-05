# Security

## What PushFPS Native does on your PC

- It is one file, `dxgi.dll`, placed beside a game's program by the PushFPS Native app. Windows
  loads it into that game only; nothing is installed system-wide, no service, no driver, no
  start-up entry, nothing in the registry.
- Inside the game it passes every graphics call on to Windows' own `dxgi.dll` and takes over a few
  functions (swapchain creation, back-buffer views, and raw mouse input only while its menu is open).
- It writes only to `%LOCALAPPDATA%\PushFPS Native` (the settings of each game and a log).
- It never connects to the internet, needs no account and collects nothing. Neither does the app;
  its links open in your browser.
- It stays out of games where it finds an anti-cheat (and the app refuses to install there), and it
  can be switched off for a game at any time: in its menu, in the app, with a file called
  `pushfps-native.off` beside the game, or with the environment variable `PUSHFPS_NATIVE_DISABLE=1`.
- Removing it (the app's Remove button, or deleting `dxgi.dll`) leaves the game exactly as it was.

## Reporting a problem

Please report security problems privately through GitHub's
[private vulnerability reporting](https://github.com/DosukaSOL/PushFPS-Native/security/advisories/new)
for this repository, not in a public issue.
