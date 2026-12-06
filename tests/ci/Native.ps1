# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#
# Dot-sourced by the build's steps (". .\tests\ci\Native.ps1"). PushFPS Native does nothing in a program
# its app did not install it for, so the tests put it beside a test game the way a person does: with the
# app. The test games are games nobody could check (they are not Steam's), so the installation carries the
# word that they are single-player games without anti-cheat.

$script:NativeApp = (Resolve-Path "build\launcher\Release\PushFPS Native.exe").Path

# Runs the app's command line and returns its exit code.
function Invoke-NativeApp([string[]]$a) {
  (Start-Process -FilePath $script:NativeApp -ArgumentList $a -Wait -PassThru -NoNewWindow).ExitCode
}

# Installs PushFPS Native for one program (after taking away what an earlier step installed in the folder).
# -As: the library name to install under (dxgi.dll, d3d9.dll, d3d8.dll, opengl32.dll, vulkan-1.dll);
# without it the app reads the library from the program, as it does for a person.
function Install-Native([string]$exe, [string]$as = "") {
  $null = Invoke-NativeApp @("--remove", "`"$exe`"")
  $a = @("--install", "`"$exe`"", "--confirm-single-player")
  if ($as) { $a += @("--as", $as) }
  $code = Invoke-NativeApp $a
  if ($code -ne 0) { throw "PushFPS Native could not be installed for $exe (the app's exit code: $code)" }
}

# The app's --check --json for a program, as an object.
function Get-NativeCheck([string]$exe, [string[]]$more = @()) {
  $j = (& $script:NativeApp --check $exe --json @more | Out-String | ConvertFrom-Json)
  # The check's exit code is its answer (13: your word is needed, ...), not a failure: a step whose last
  # program was this one would otherwise end with it.
  $global:LASTEXITCODE = 0
  $j
}

# The log and the settings file of a program. PushFPS Native names both after the program's file name, and
# a second game with the same file name gets names of its own (the build installs the same test game in
# many folders). The app says which; PushFPS Native inside the program decides the same way, so ask after
# installing and before the program runs.
function Get-NativeLog([string]$exe) {
  "$env:LOCALAPPDATA\PushFPS Native\logs\$((Get-NativeCheck $exe).logFile)"
}
function Get-NativeSettings([string]$exe) {
  "$env:LOCALAPPDATA\PushFPS Native\games\$((Get-NativeCheck $exe).settingsFile)"
}
