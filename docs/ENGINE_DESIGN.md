# How the engine hands frames over

What runs on which thread, who may touch a shared texture at any moment, how long anything waits, and
what happens when something fails. The rules here are the ones the code enforces
(`src/core/SlotOwnership.h`, `src/engine/Engine.cpp`, `src/front/Deliver.h`); when one changes, change
this file with it.

## The parts

A game draws into back buffers that PushFPS Native hands it. At every present, the game's side copies
the finished frame into one of three **shared textures** that belong to PushFPS Native's own Direct3D 11
device (the engine), and puts it in a queue of at most one frame. The engine's **presenter thread** takes
it from there, makes the frames in between, lays the menu over them and shows them on the engine's own
swapchain, which is the only real swapchain on the game's window.

| Thread | What it does | What it may touch |
|---|---|---|
| The game's thread (whichever calls present, resize and so on) | the copy into a shared texture, on the game's own device; pauses and resumes the presenter for anything structural (resize, fullscreen, a change of output format) | its own device; the engine's device context only while the presenter is stopped |
| The presenter | reads the shared textures, frame generation, the menu, presenting | the engine's device context; never the game's device |
| The recorder's writer and file threads | encoding and files | pictures the presenter gave them; never a shared texture |

Two devices write and read the same texture, so each hand-over is ordered by one of three means, chosen
when the swapchain is made:

| How | Used for | The game may write when | The presenter may read when |
|---|---|---|---|
| Two shared fences (`ready`, `free`) | Direct3D 11, 12, 9 (through D3D9On12), OpenGL with interop, Vulkan with shared memory | the `free` value of the texture's last reading has been reached | the `ready` value signalled after the game's copy has been reached |
| A keyed mutex | Direct3D 10 where the card opens keyed-mutex textures | it holds the mutex with key 0 | it holds the mutex with key 1 |
| The processor | Direct3D 10 elsewhere; OpenGL and Vulkan without sharing | the presenter has seen its own reading finish (it waits for that) | the game has seen its copy finish, or sends the pixels themselves |

## Who owns a texture

Every shared texture is in exactly one state. Each step below is a function in
`src/core/SlotOwnership.h`; a step that is not allowed from the texture's state changes nothing, is
counted as a violation and is written to the log (`ownership: N steps were refused`). The build fails
when any test game's log holds that line.

| State | Owner | Left by |
|---|---|---|
| Free | nobody | the game takes it (`gameTakes`) |
| Writing | the game | it hands the frame over (`gameSubmits`), gives it back after a failed copy (`gameGivesBack`), or finds its last reading unfinished (`gameFindsItBusy`) |
| Queued | nobody: it waits | the presenter takes it (`engineTakes`), or the frame is not shown (`frameNotReady`, `frameDropped`) |
| Reading | the presenter | it keeps the frame for the next pair (`engineHolds`) or is done (`engineReleases`) |
| Held | the presenter | it is done (`engineReleases`) |
| Stuck | nobody, and nobody may touch it | the presenter gets it back (`reclaim`), or the textures are made anew |

The two rules everything follows from:

1. **The presenter reads a texture only in Reading or Held, and with a keyed mutex only after
   `AcquireSync` returned `S_OK`.** A timeout and an abandoned mutex are not failures as an `HRESULT`,
   and they are not ownership: the frame is not shown, and nothing of the texture is read.
2. **`ReleaseSync` is called only for a key that `AcquireSync` gave, once.** The state remembers whether
   the presenter holds the key; a texture it does not hold the key of is never released.

A hand-over that fails does not make the texture free on a guess. It becomes **Stuck**:

| Why | What is tried again, before every frame | When it is free again |
|---|---|---|
| The key was not handed over in time | `AcquireSync(1)` without waiting; when it gives the key, the key goes straight back to the game | at once then |
| The mutex was abandoned (the other device is gone) | nothing | only when the textures are made anew |
| The last reading had not finished in time | the `free` fence's value is looked at | when it has reached the reading's value |

With one texture set aside the other two still carry the game's frames (one fewer in flight); with two set
aside the game's presents find nothing free and drop frames, which the log says.

## Nothing waits for ever

| Wait | Where | At most | Then |
|---|---|---|---|
| A free texture | the game's thread, `Engine::acquire` | 1 s (not at all with `DXGI_PRESENT_DO_NOT_WAIT`) | the frame is dropped and counted |
| The texture's last reading finished | the game's thread, `Engine::waitFree`, before its copy queues a wait on the game's own graphics queue | 1 s | the texture is set aside, the frame is not handed over |
| The Direct3D 10 keyed mutex, key 0 | the game's thread | 1 s | the frame is not handed over |
| A Direct3D 10 copy finished (processor) | the game's thread: asked a few times, then asleep in between | 1 s | the frame is not handed over |
| The game's copy finished | the presenter, `Engine::waitReady`, before anything is queued on its own graphics queue | 3 s | the frame is not shown |
| The keyed mutex, key 1 | the presenter | 2 s | the frame is not shown, the texture is set aside; after three in a row frames are handed over on the processor from then on |
| The presenter's own reading finished (processor) | the presenter | 2 s | the texture is set aside |
| The presenter stopped | the game's thread, `Engine::pause` | 5 s | nothing is changed; the call that needed it answers `DXGI_ERROR_WAS_STILL_DRAWING` |
| Lower delay: the game's previous frame finished | the game's thread | 0.25 s | goes on |

The two waits that used to be queued on a graphics queue with no deadline (the game's wait for `free`,
the presenter's for `ready`) are still queued there, because that is what orders the two devices, but
only after the same value has been waited for on the processor with a deadline. A reading or a copy that
never finishes costs one frame, not a queue.

A present of the game's that hands no frame over (nothing free, a failed copy, a texture still being
read, the device gone) releases the game's frame-latency object once, as a shown frame would: a game
that waits for that object before every frame is never left waiting for a frame that will not come.

## Locks

One mutex (`Engine::mutex_`) guards the queue, every texture's state, the counters and the pause flags.
No call into a graphics driver is made while it is held, with one exception: a pause, with the presenter
stopped, takes a queued frame's keyed mutex for at most half a second to hand the texture back. The
recorder has its own locks, taken only by its own threads and by the presenter in short calls that never
hold `Engine::mutex_`. The menu's and the settings' locks are leaves. So there is no order in which two
of them are held at once.

The engine's device context is used by one thread at a time: by the presenter while it runs, by the
game's thread only between `pause()` returning true and `resume()`.

## When something fails

| What | What PushFPS Native does | What the game sees |
|---|---|---|
| A frame's copy never finishes, a key is not handed over, a reading never finishes | that frame is not shown; the texture is set aside if it cannot be known to be free; counted and logged | its present succeeds; one frame fewer on screen |
| An exception inside the presenter (a fault in a graphics driver) | frame generation, HDR, the menu and recording stop; a recording in progress is finished; the menu gives the keys and mouse back; every frame is shown untouched from then on | the picture, without effects |
| A second exception while showing frames untouched | nothing more is shown, and that is not passed off as a working picture | its present answers "device removed" |
| The engine's device is removed or reset | nothing more is read, copied or waited for; a recording in progress is finished | Direct3D 10 to 12: `DXGI_ERROR_DEVICE_REMOVED` from Present. Direct3D 8 and 9: `D3DERR_DEVICELOST`. Vulkan: `VK_ERROR_DEVICE_LOST` from `vkQueuePresentKHR`. OpenGL has no way to say it: the picture stops, and the log says why |
| The presenter does not stop for a resize or a change of fullscreen | nothing is changed | the call answers `DXGI_ERROR_WAS_STILL_DRAWING` |

After a lost device the way back is the game's own: a game that makes its device and swapchain again
gets a new engine with them. PushFPS Native does not make its device again by itself.

The log's last lines of a session say what happened, when anything did: frames taken, frames not shown
and why (key not handed over, key abandoned, copy not finished, device gone, stale), readings not
finished in time, textures taken back into use, and how often the presenter did not stop in time.

## What has been run, and what has not

Run by the build on every change, on Windows' software renderer (WARP) and Mesa's lavapipe:

- `tests/unit/OwnershipTests.cpp`: every step from every state, and 1.6 million random steps of a game
  thread and a presenter with every failure thrown in, in which a pretend keyed mutex and a pretend
  texture check that nothing is read that is not owned and no key is released that is not held. Also
  under AddressSanitizer and UndefinedBehaviorSanitizer.
- The step "Faults in the hand-over of frames": PushFPS Native acts the failures out in test mode
  (`PUSHFPS_NATIVE_TEST_FAULT`, only with `PUSHFPS_NATIVE_TEST_DIR`) inside the test games of every
  library: a copy that never finishes, a reading that never finishes, a lost device, an exception in the
  presenter, a second one, and several at once while the game changes its size every third frame and its
  window is minimised and restored. Each game has 90 seconds to end; each log must hold the right lines
  and no refused step.

Not run anywhere, and so not known:

- **The keyed-mutex path.** WARP opens no keyed-mutex texture of another device, so on the build machine
  Direct3D 10 always takes the processor path. The keyed path is the same ownership code with the mutex
  calls added, read line by line; it has run on no machine.
- **A real lost device** (a driver reset, a card unplugged, a driver update while a game runs), and a
  real fault inside a graphics driver. Both are acted out by the test mode only.
- **Sharing on real cards**: OpenGL's interop and Vulkan's shared memory run as the processor copy on
  the build machine.
- **Long runs.** Nothing here ran for an hour, with monitors switched, or in a real game.
