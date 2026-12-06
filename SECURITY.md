# Security

## What PushFPS Native does on your PC

- **In a game:** its DLL, placed beside the game's program by the PushFPS Native app and named after
  the graphics library the game uses (`dxgi.dll`, `d3d9.dll`, `d3d8.dll`, `opengl32.dll` or
  `vulkan-1.dll`), with two small text notes beside it (`pushfps-native-target.txt`: the program it is
  for; `pushfps-native-install.ini`: what exactly was installed). Windows loads the DLL into that game only. It passes every graphics call on to Windows'
  own library and takes over a few functions (where the game's frames are shown, the depth buffer of a
  Direct3D 11 game, and raw mouse input only while its menu is open).
- **The DLL never connects to the internet.** It writes only to `%LOCALAPPDATA%\PushFPS Native` (each
  game's settings, a log, the instant replay's pieces) and, when you record, to your recordings folder
  (Videos\PushFPS Native unless you chose another).
- **The app** installs itself, when you choose to, in `%LOCALAPPDATA%\Programs\PushFPS Native` for your
  Windows account only, with a Start menu entry and an entry in Windows' list of apps (no
  administrator rights, no service, no driver, no start-up entry). It never installs into PushFPS's
  folder, and a copy that PushFPS brought along is updated by PushFPS, never by itself.
- **Updates (the app only):** once a day (you can turn it off) the app asks GitHub for this repository's
  latest release. It downloads only that release's own files, from GitHub's own servers over HTTPS
  (Windows' WinHTTP, certificates checked by Windows), and installs them only when:
  - the release is a full release with a plain version newer than the app's,
  - every address is exactly this repository's release address for that version and file,
  - the checksum list (`SHA256SUMS.txt`) carries a valid signature from PushFPS Native's release key
    (RSA-PSS with SHA-256; the public key is built into the app, fingerprint `01a5c79c632e7296`; the
    private key exists only as a secret of this repository's release job),
  - the list names this very version (an older signed list cannot be passed off as a newer release),
  - and every file's SHA-256 matches the signed list.
  Everything is downloaded and checked before anything is replaced; the files of the version before are
  kept until the new app has started. **PushFPS Native never downloads anything made by anyone else**:
  no third-party installer, tool or component, ever.
- It needs no account, has no analytics and collects nothing.
- It stays out of games where it finds an anti-cheat (and the app refuses to install there), out of
  games nobody could check until you have given your word for them, and out of every program its app
  did not install it for: a copy put there by hand, a game that was renamed, moved or copied, a file
  that was changed ([docs/ELIGIBILITY.md](docs/ELIGIBILITY.md)). It can be switched off for a game at any
  time: in its menu, in the app, with a file called `pushfps-native.off` beside the game, or with the
  environment variable `PUSHFPS_NATIVE_DISABLE=1`. Switched off, the file is still loaded by the game,
  and an anti-cheat can notice a file it does not know: remove it from a game before playing that game
  online.
- Removing it from a game (the app's Remove button) takes its DLL and its two notes away again and
  gives a mod it kept its own name back; the app says what it did. A file that is not PushFPS Native's
  own is only ever renamed, never deleted or written over. A change that fails is undone, and one that
  was interrupted is finished or undone the next time
  ([how, and how to take it out by hand](docs/SECURITY_AND_INSTALL_RECOVERY.md)). Removing the app (Windows' list of apps) removes it from every game first,
  unless PushFPS's Native mode still uses it (then the games keep it; remove it from a game there).

## Checking a download yourself

Every release has `SHA256SUMS.txt` and, signed, `SHA256SUMS.txt.sig`. With OpenSSL and the public key in
[launcher/UpdateKey.h](launcher/UpdateKey.h) saved as `key.pem`:

```
openssl dgst -sha256 -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:32 -verify key.pem -signature SHA256SUMS.txt.sig SHA256SUMS.txt
```

then compare the files' SHA-256 with the list (`Get-FileHash` in PowerShell). Or let the app check it:
`"PushFPS Native.exe" --verify-signature SHA256SUMS.txt SHA256SUMS.txt.sig`.

## Reporting a problem

Please report security problems privately through GitHub's
[private vulnerability reporting](https://github.com/DosukaSOL/PushFPS-Native/security/advisories/new)
for this repository, not in a public issue.
