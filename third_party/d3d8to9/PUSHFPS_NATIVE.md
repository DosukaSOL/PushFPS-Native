# d3d8to9 in PushFPS Native

From https://github.com/crosire/d3d8to9 at commit 3017d01f15d6f6918886fa2bcaea869cf8987341 (BSD 2-clause,
LICENSE.md), unchanged. Its own entry point (`source/d3d8to9.cpp`: `Direct3DCreate8`, the D3DX function
pointers, the log file and a dialog asking to install the DirectX End-User Runtime) is not taken:
PushFPS Native's `src/front/D3D8.cpp` replaces it, writes no `d3d8.log` beside the game (built with
`D3D8TO9NOLOG`) and shows no dialog. Direct3D 9 comes from PushFPS Native's own front
(`src/front/D3D9.cpp`), so a Direct3D 8 game goes through the same path as a Direct3D 9 one.
