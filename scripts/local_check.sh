#!/usr/bin/env bash
# Local checks without Windows: compiles every Windows source with llvm-mingw (syntax and types; the
# shaders are stubs) and links the DLL. Releases are built with MSVC in CI, never with this.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
CXX=${CXX:-/home/claude/tools/llvm-mingw/bin/x86_64-w64-mingw32-clang++}
CC=${CC:-/home/claude/tools/llvm-mingw/bin/x86_64-w64-mingw32-clang}
out=/tmp/pfn-local
rm -rf "$out"; mkdir -p "$out/shaders"
for spec in "fg_luma_cs g_fg_luma" "fg_down_cs g_fg_down" "fg_stats_cs g_fg_stats" "fg_motion_cs g_fg_motion" "fg_cut_cs g_fg_cut" \
            "fg_median_cs g_fg_median" "fg_still_cs g_fg_still" "fg_interp_cs g_fg_interp" "present_vs g_present_vs" \
            "present_ps g_present_ps" "present_overlay_ps g_present_overlay_ps"; do
  set -- $spec; printf 'const unsigned char %s[] = {0};\n' "$2" > "$out/shaders/$1.h"
done
flags=(-std=c++20 -O1 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN
       '-DPFN_VERSION_STRING="1.0.0"' -I"$here/src" -I"$out/shaders" -I"$here/third_party/minhook/include" -I"$here/third_party/imgui"
       -I"$here/third_party/imgui/backends" -fms-extensions -DIMGUI_DISABLE_OBSOLETE_FUNCTIONS -DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
objs=()
for f in "$@"; do :; done
srcs=(src/core/Log.cpp src/core/Paths.cpp src/core/SteamLookup.cpp src/proxy/Proxy.cpp src/hooks/Hooks.cpp src/engine/Engine.cpp src/engine/FgPipeline.cpp
      src/engine/PresentPass.cpp src/engine/Overlay.cpp src/engine/Ui.cpp src/engine/Input.cpp src/engine/Store.cpp src/engine/TestDump.cpp
      src/swapchain/SwapChainProxy.cpp src/swapchain/GameSide11.cpp src/swapchain/GameSide12.cpp
      third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp third_party/imgui/imgui_tables.cpp third_party/imgui/imgui_widgets.cpp
      third_party/imgui/backends/imgui_impl_dx11.cpp)
for s in "${srcs[@]}"; do
  o="$out/$(echo "$s" | tr '/' '_').o"
  extra=()
  case "$s" in third_party/*) extra=(-w);; esac
  "$CXX" "${flags[@]}" "${extra[@]}" -c "$here/$s" -o "$o"
  objs+=("$o")
done
for s in third_party/minhook/src/buffer.c third_party/minhook/src/hook.c third_party/minhook/src/trampoline.c third_party/minhook/src/hde/hde64.c; do
  o="$out/$(echo "$s" | tr '/' '_').o"; "$CC" -O1 -w -c "$here/$s" -o "$o"; objs+=("$o")
done
"$CC" -c "$here/src/proxy/thunks_gnu.S" -o "$out/thunks.o"; objs+=("$out/thunks.o")
"$CXX" -shared -o "$out/dxgi.dll" "${objs[@]}" "$here/src/proxy/dxgi.def" -static -ld3d11 -ld3dcompiler_47 -luser32 -lshell32 -lole32 -lgdi32 -ladvapi32 -Wl,--kill-at
"$CXX" -std=c++20 -fsyntax-only "$here/tests/unit/WindowsHeadersTest.cpp"
# The app: compiled, not linked (its window needs the Dear ImGui Win32 backend).
for s in launcher/Install.cpp launcher/Main.cpp; do
  "$CXX" "${flags[@]}" -DPFN_VERSION_COMMA=1,0,0,0 -fsyntax-only "$here/$s"
done
echo "linked $out/dxgi.dll"
