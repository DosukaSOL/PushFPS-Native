# The swapchain a game gets: every call, and who answers it

A Direct3D 10, 11 or 12 game that PushFPS Native works in does not get Windows' swapchain. It gets
PushFPS Native's (`src/swapchain/SwapChainProxy.cpp`), which hands the game's frames to PushFPS Native's
engine; the engine has a swapchain of Windows' own on the same window and presents to it.

The rule for every call: it is answered as Windows would answer it for that swapchain, or it is handed to
Windows, or the swapchain is not PushFPS Native's in the first place. A call is never taken and ignored.

## Which swapchains PushFPS Native stands in for

| Made with | |
|---|---|
| `CreateSwapChain`, `CreateSwapChainForHwnd` on a window | PushFPS Native's, unless one of the lines below holds |
| `CreateSwapChainForComposition`, `…ForCompositionSurfaceHandle`, `…ForCoreWindow` | Windows' own, untouched (never hooked) |
| A format PushFPS Native does not carry, stereo, more than 16 buffers | Windows' own |
| Flags: GDI compatible, display only, restricted content, hardware protected, foreground layer, full-screen video, YUV video, restricted to a shared-resource driver | Windows' own |
| A device that is neither Direct3D 10/11 nor a Direct3D 12 queue | Windows' own |
| The engine or the game's buffers cannot be made | Windows' own |
| Made by a graphics driver for itself, or by another PushFPS Native in the same program | Windows' own |

"Windows' own" means the game's call goes to Windows exactly as it was made; the log says why.

## Every call

*Own*: answered by PushFPS Native from what the game asked for. *Windows*: handed to the swapchain
PushFPS Native presents with, which is on the same window and has the same size.

### IUnknown, IDXGIObject, IDXGIDeviceSubObject

| Call | Answer |
|---|---|
| `QueryInterface` | Own: `IUnknown`, `IDXGIObject`, `IDXGIDeviceSubObject`, `IDXGISwapChain` to `IDXGISwapChain4`. Anything else `E_NOINTERFACE` |
| `SetPrivateData`, `SetPrivateDataInterface`, `GetPrivateData` | Windows (kept on the swapchain PushFPS Native presents with; what is set is what is read) |
| `GetParent` | Own: the factory the game made it with |
| `GetDevice` | Own: the device the game made it with. A Direct3D 12 swapchain answers for the device its queue belongs to and, as Windows' does, not for the queue itself (`E_NOINTERFACE`) |

### IDXGISwapChain

| Call | Answer |
|---|---|
| `Present` | Own. The frame goes to the engine. `DXGI_PRESENT_TEST` changes nothing and reports occlusion or a lost device. `DXGI_PRESENT_DO_NOT_WAIT` answers `DXGI_ERROR_WAS_STILL_DRAWING` when the frame could not be handed over at once. A lost device is told as Windows tells it |
| `GetBuffer` | Own: the game's buffers. An index past the last buffer is `DXGI_ERROR_INVALID_CALL`. A Direct3D 11 game draws into buffer 0 every frame, as with Windows' swapchain |
| `SetFullscreenState`, `GetFullscreenState` | Own, carried out on the swapchain PushFPS Native presents with |
| `GetDesc` | Own: what the game asked for, with the current full-screen state |
| `ResizeBuffers` | Own, all or nothing (`docs/ENGINE_DESIGN.md`). Refused with `DXGI_ERROR_INVALID_CALL` while the game holds a buffer, for a format or flags PushFPS Native does not stand in for, for more than 16 buffers |
| `ResizeTarget` | Windows |
| `GetContainingOutput` | Windows |
| `GetFrameStatistics` | Windows' answer about the screen (when it last showed a frame), with the count of presents shown given in the game's own numbers: the game's presents less the frames still on their way. Windows' own count is of the swapchain PushFPS Native presents with, which also shows the frames in between |
| `GetLastPresentCount` | Own: the game's presents |

### IDXGISwapChain1

| Call | Answer |
|---|---|
| `GetDesc1`, `GetFullscreenDesc`, `GetHwnd` | Own |
| `GetCoreWindow` | `DXGI_ERROR_INVALID_CALL`: the swapchain is a window's (a CoreWindow's is never PushFPS Native's) |
| `Present1` | Own. Dirty rectangles and a scroll are put together into the whole picture before the frame is handed over (`GameSide::composePartial`); where that cannot be done the buffer is shown as it is and the log says so. Dirty rectangles announced and none given: `DXGI_ERROR_INVALID_CALL` |
| `IsTemporaryMonoSupported` | `FALSE` (a stereo swapchain is never PushFPS Native's) |
| `GetRestrictToOutput` | Windows |
| `SetBackgroundColor`, `GetBackgroundColor` | Windows |
| `SetRotation`, `GetRotation` | Windows. The picture is shown as the game asked; the menu and recordings turn with it, and the log says once that the game uses it |

### IDXGISwapChain2

| Call | Answer |
|---|---|
| `SetSourceSize`, `GetSourceSize` | Windows. The part of the buffers the game names is the part Windows shows. Frames are made from the whole buffer, and the menu and recordings are of the whole buffer; the log says once that the game uses it |
| `SetMaximumFrameLatency`, `GetMaximumFrameLatency` | Own, for a swapchain made with the waitable object: 1 or more (Windows takes more than the 16 its documentation names, and so does this; at most 16 frames are kept waiting all the same). `DXGI_ERROR_INVALID_CALL` for 0 and for any other swapchain, as Windows answers |
| `GetFrameLatencyWaitableObject` | Own: a handle the game closes, signalled once for every frame of the game's that has been shown, and also for a present that handed no frame over (a game that waits before every frame never waits for a frame that will not come). Null for a swapchain made without it |
| `SetMatrixTransform`, `GetMatrixTransform` | `DXGI_ERROR_INVALID_CALL`: only a composition swapchain has one, and that is never PushFPS Native's |

### IDXGISwapChain3

| Call | Answer |
|---|---|
| `GetCurrentBackBufferIndex` | Own: the buffer the game draws into next (Direct3D 12: each in turn; Direct3D 11: 0) |
| `CheckColorSpaceSupport` | Own: sRGB always; HDR10 for a 10-bit swapchain when the screen is in HDR; scRGB for a 16-bit float swapchain. Nothing else |
| `SetColorSpace1` | Own: the engine takes the game's colour space as the meaning of its frames. Exactly what `CheckColorSpaceSupport` names is taken (HDR10 from a 10-bit swapchain also on a screen that is not in HDR); anything else is `E_INVALIDARG` |
| `ResizeBuffers1` | Own, as `ResizeBuffers`. Refused with `DXGI_ERROR_INVALID_CALL` when a buffer is asked for on another graphics card, when buffers are to be presented from different queues, or from a queue the frames cannot go through |

### IDXGISwapChain4

| Call | Answer |
|---|---|
| `SetHDRMetaData` | Own: handed on with the picture when the game's frames are shown as HDR |

## Where the answers differ from Windows' own

The build runs a program that asks a window's swapchain a fixed list of things
(`tests/games/SwapContract.cpp`): once alone, so Windows' own swapchain answers, and once with PushFPS
Native installed for it. Direct3D 11 and 12, with and without the waitable object, flip discard and flip
sequential. Every answer must be Windows', word for word, but for the ones listed here with their reason
(`tests/ci/swap-contract-allowed.txt` is the same list for the build):

| The call | Windows | PushFPS Native | Why |
|---|---|---|---|
| `CheckColorSpaceSupport` for HDR10 on an 8-bit swapchain | can be presented | cannot | PushFPS Native has a path for HDR10 from a 10-bit picture only. Saying yes and then showing the picture as plain sRGB would be taking it and ignoring it, so it says no and refuses `SetColorSpace1` for it |

The first run of the comparison (Windows Server 2022, the software renderer) found seven answers that
differed without a reason, and they are Windows' now: `GetDesc` and `GetBuffer` with no place for the
answer (`E_INVALIDARG`, `DXGI_ERROR_INVALID_CALL`), the refresh rate of a swapchain made without a
fullscreen description (0/1), `ResizeBuffers` to a format or a count Windows does not take
(`E_INVALIDARG`), `SetMaximumFrameLatency` above 16 (taken), and a Direct3D 12 swapchain asked for its
queue through `GetDevice` (`E_NOINTERFACE`: Windows answers only for the queue's device).

One thing is not asked of a flip-sequential swapchain: `Present1` with dirty rectangles announced and no
rectangles given. Windows' own swapchain of that kind reads the rectangles from nowhere and the program
ends; PushFPS Native answers `DXGI_ERROR_INVALID_CALL`.

## What this does not cover

- What Windows does with a source size or a rotation is Windows' own doing on the screen; the build
  cannot see the screen, so only the calls' answers are compared.
- The comparison runs on Windows' software renderer. A graphics card's driver may answer some calls
  differently (full-screen states, colour spaces of an HDR screen); none of that has been compared.
- Full-screen switching is not played by the comparison (the build machine has no screen to switch).
- A second swapchain in one program, and a swapchain on a child window, are handled like the first; the
  test games do not make two.
