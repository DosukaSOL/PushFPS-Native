# Third-party code in PushFPS Native

PushFPS Native itself is free software under the GNU General Public License 3.0 (see `LICENSE`).
It contains the following code by others, unchanged, in `third_party/`. Their licences are
compatible with the GPL 3.0 and their full texts ship in the same folders.

| Project | Version | Licence | Used for |
|---|---|---|---|
| [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut | 1.92.9b | MIT (`third_party/imgui/LICENSE.txt`) | The in-game menu and the app's window |
| [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu | 1.3 series | BSD 2-clause (`third_party/minhook/LICENSE.txt`) | Taking over the few Windows functions PushFPS Native needs |

The PushFPS logo and chevrons come from [PushFPS](https://github.com/DosukaSOL/PushFPS) (GPL 3.0,
same owner). The word "Native" in the logo was set in Inter Display (SIL Open Font License 1.1); the
font itself is not included.

PushFPS Native contains no code, models or files from NVIDIA, AMD or Intel, and uses none of their
SDKs. Its frame generation and its HDR conversion are its own.
