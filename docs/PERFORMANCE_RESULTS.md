# Measured results

Only numbers that were measured are here, each with what it was measured on. There is no number here
for a real game's frame rate with PushFPS Native on a range of cards, because nobody has measured one.

## On the build machine (no graphics card)

Windows Server 2022, WARP (Windows' software renderer), Windows' software video encoder. Builds
47711961265 and 47714757748, 6 and 7 December 2026. These say that the code does what its reference says. They say nothing
about speed on a graphics card or about a real game's picture.

**Frame generation, the card's frames against the plain C++ reference.** 34 runs of the test games
(Direct3D 8 to 12, OpenGL, Vulkan, 32-bit and 64-bit, 2X to 4X, with depth, with resizes):

| | |
|---|---|
| A made frame against the reference, average of a run | 73.3 to 73.8 dB |
| The worst single frame of any run | 62.7 dB |
| The build's pass marks | above 38 dB on average, every frame above 30 dB |

**Frame generation against the true frame.** The test scene is drawn by a formula, so the frame that
should stand between two frames can be drawn exactly:

| | |
|---|---|
| A made frame is closer to the true frame than a plain blend of the two frames by | 5.2 to 5.7 dB on average, in runs of 35 made frames and more (the pass mark is 5 dB) |
| The same for the first made frames of a session, each by itself | 4.5 to 5.6 dB (the pass mark for a run of fewer than 8 such frames is 3 dB each) |
| A HUD that stands still, once it has stood still a few frames | off by about 0.0004 of full scale (the pass mark is 0.02) |

A session's first made frames gain less than its later ones: nothing has stood still long enough to be held
yet. With AI picture enhancement only the frames before the model starts have a true frame to compare with,
two to four of them as the build machine's timing has it; their average was 5.14 dB in three builds and
4.96 dB in a fourth, which is why so few frames are held to a floor each and not to a run's average.

**Where a made frame is worst** (`src/fg/Quality.h`; build 47718564472, the Direct3D 11 and 12 runs at
2X to 4X, 36 or 37 made frames each):

| Against the true frame | A made frame | A plain blend |
|---|---|---|
| Structural similarity (1 = the same picture), average | 0.925 | 0.420 |
| the same, the worst tenth of the frames | 0.901 | 0.408 |
| The whole frame's PSNR, average | 26.8 dB (the worst tenth 24.9 dB) | 22 to 23 dB |
| The least accurate of 16 x 9 places of a frame, average | 13.5 to 13.9 dB | 12.9 to 13.1 dB |
| the same, the worst tenth of the frames | 12.2 dB | 12.0 dB |

The last two rows are the reason these are measured: in the place of the test scene that the frame
generation follows worst, a made frame is hardly better than a blend, and the frame's average does not
show it. No pass mark hangs on these numbers yet.

**Recording** (Windows' software encoder, 320 x 184 test picture):

| | |
|---|---|
| A recording in parts: the frame a part begins with | the frame after the one the part before ended with, in all 11 joints measured |
| The instant replay: the longest gap between two frames of a saved replay | 118 ms (183 ms before encoders were opened on a thread of their own) |
| Near lossless, constant bit rate, constant quality 70: file sizes of the same clip | 470 KB, 507 KB, 219 KB: the encoder took each setting |

## On a real card

One observation, by the project's owner, on an RTX 50 card in a Direct3D 12 game at 4K with test build
1.1.90:

| | |
|---|---|
| AI picture enhancement with the model working at the game's own 4K size | the game's frame rate fell from about 200 to about 70 |

That is one game, one card, one setting, read off a frame rate counter. The model's work grows with the
size it works at ("The model works at" in the menu: up to 1080p is a quarter of the work of 4K). Frame generation's
own cost on that card was not written down.

The six cards PushFPS Native was tested on (`docs/COMPATIBILITY_MATRIX.md`: the owner's word, 7 December
2026) came without a measured number, so there is no row for any of them here. A number goes into this
document only when somebody measured it, with the card, the game, the size and the setting.

## What is not here, and why

- **Frame rates and frame generation's cost on a range of cards**: not measured. The in-game readout and
  *In the game: the last session* in the app show both for your own PC.
- **Delay added, measured at the screen**: not measured. It needs a camera or a light sensor.
- **Picture quality in real games**: not measured. It needs frames from a real game with the true frame
  between them, which a game does not give.
- **Comparisons with other frame generation**: none. A fair one needs the same game, the same scene, the
  same internal resolution and a true frame to measure against.
