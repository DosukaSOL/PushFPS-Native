# Third-party code in PushFPS Native

PushFPS Native itself is free software under the GNU General Public License 3.0 (see `LICENSE`).
It contains the following code by others, unchanged, in `third_party/`. Their licences are
compatible with the GPL 3.0 and their full texts ship in the same folders.

| Project | Version | Licence | Used for |
|---|---|---|---|
| [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut | 1.92.9b | MIT (`third_party/imgui/LICENSE.txt`) | The in-game menu and the app's window |
| [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu | 1.3 series | BSD 2-clause (`third_party/minhook/LICENSE.txt`) | Taking over the few Windows functions PushFPS Native needs |
| [d3d8to9](https://github.com/crosire/d3d8to9) by Patrick Mours | commit 3017d01 | BSD 2-clause (`third_party/d3d8to9/LICENSE.md`) | Direct3D 8 games, through Direct3D 9 (its own entry point is not used: `third_party/d3d8to9/PUSHFPS_NATIVE.md`) |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) by The Khronos Group | 1.4.370 | Apache 2.0 or MIT (`third_party/vulkan/LICENSES`) | The declarations of Vulkan, for Vulkan games (headers only) |

The PushFPS logo and chevrons come from [PushFPS](https://github.com/DosukaSOL/PushFPS) (GPL 3.0,
same owner). The word "Native" in the logo was set in Inter Display (SIL Open Font License 1.1); the
font itself is not included.

PushFPS Native contains no code, models or files from NVIDIA, AMD or Intel, and uses none of their
SDKs. Its frame generation and its HDR conversion are its own. Direct3D 9 games run on Windows' own
D3D9On12 (part of Windows), and OpenGL frames are handed over with the WGL_NV_DX_interop2 extension
where the graphics driver offers it (an OpenGL extension any driver may implement; no vendor code).

The list of each library's exports (`src/proxy/exports.txt`) names the functions of Windows' own
libraries and of the Khronos Vulkan loader (its `vulkan-1.def`), so PushFPS Native can stand in for them.
