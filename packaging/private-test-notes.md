## What this build is for

**AI picture enhancement inside the game**, to try on a real RTX card. On the build machine everything around
NVIDIA's model was tested against a stand-in for it; the real model has not run through this code on any
machine yet. Your run is the first.

## Before you start

- PushFPS has to be installed on this PC (AI picture enhancement working there is the best sign that the
  model's file is in place).
- A 64-bit single-player game without anti-cheat that already works with PushFPS Native.

## Steps

1. Download the zip below and unzip it anywhere (not into the installed PushFPS Native's folder).
2. Close the game. Start **PushFPS Native.exe** from the unzipped folder, select the game and press **Update**
   (or **Install**). The app says which version is in the game now: it must be this build's (1.1.90).
3. Start the game. Open the menu (Ctrl+Shift+N), tab **AI enhancement**, tick **Re-light the game's picture
   with a neural model**.
4. Read the line under the switch:
   - **Running: the model works at ..., X ms a frame** means it runs. Try Subtle / Balanced / Strong, the
     Strength slider, and **Split view** (left half as the game made it).
   - **Starting...** for more than a few seconds, or any orange line: it did not start. The line says why.
5. Play a few minutes with it on, with frame generation on as well.

## What I need back

- What the line under the switch said.
- The log: `%LOCALAPPDATA%\PushFPS Native\logs\<the game's exe name>.log` (paste the lines that start with
  `AI picture enhancement:` and `enhance:`, or send the whole file).
- If it ran: does the picture look as it does in PushFPS at the same look? Anything wrong at the picture's
  edges, in the HUD, or when the game changes resolution?

## If something goes wrong

The feature switches itself off for the session when the model fails or does not answer in time; the game
goes on. If a game does not start with this build, press **Remove** for it in the app (or delete the
`dxgi.dll` the app put beside the game) and tell me. To go back to the released version, open the installed
PushFPS Native and press **Update** for the game.
