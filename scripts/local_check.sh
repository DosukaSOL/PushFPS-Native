#!/usr/bin/env bash
# Local checks without Windows: compiles every Windows source with llvm-mingw for 64-bit and 32-bit
# (syntax and types; the shaders are stubs) and links the DLL both ways. Releases are built with MSVC
# in CI, never with this.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
tools=${LLVM_MINGW:-/home/claude/tools/llvm-mingw/bin}
archs=${ARCHS:-"x86_64 i686"}
# llvm-mingw's headers do not turn `small` into `char` as Microsoft's do: look for those names first.
python3 "$here/scripts/check_windows_names.py" "$here"
srcs=(src/core/Log.cpp src/core/Paths.cpp src/core/SteamLookup.cpp src/proxy/Proxy.cpp src/hooks/Hooks.cpp src/engine/Engine.cpp src/engine/FgPipeline.cpp
      src/engine/PresentPass.cpp src/engine/Overlay.cpp src/engine/Ui.cpp src/engine/Input.cpp src/engine/Store.cpp src/engine/TestDump.cpp
      src/swapchain/SwapChainProxy.cpp src/swapchain/GameSide11.cpp src/swapchain/GameSide12.cpp src/enhance/NgxRuntime.cpp src/enhance/Enhancer.cpp
      $(cd "$here" && ls src/front/*.cpp src/record/*.cpp src/swapchain/GameSide10.cpp third_party/d3d8to9/*.cpp 2>/dev/null || true)
      third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp third_party/imgui/imgui_tables.cpp third_party/imgui/imgui_widgets.cpp
      third_party/imgui/backends/imgui_impl_dx11.cpp)
for arch in $archs; do
  CXX=$tools/$arch-w64-mingw32-clang++
  CC=$tools/$arch-w64-mingw32-clang
  out=/tmp/pfn-local-$arch
  rm -rf "$out"; mkdir -p "$out/shaders"
  for f in "$here"/src/shaders/*.hlsl; do :; done
  grep -h "^pfn_shader(" "$here/CMakeLists.txt" | sed 's/pfn_shader(\(.*\))/\1/' | while read -r file entry profile name var; do
    printf 'const unsigned char %s[] = {0};\n' "$var" > "$out/shaders/$name.h"
  done
  flags=(-std=c++20 -O1 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN
         '-DPFN_VERSION_STRING="1.0.0"' -I"$here/src" -I"$out/shaders" -I"$here/third_party/minhook/include" -I"$here/third_party/imgui"
         -I"$here/third_party/imgui/backends" -I"$here/third_party/vulkan/include" -I"$here/third_party/d3d8to9" -fms-extensions
         -DIMGUI_DISABLE_OBSOLETE_FUNCTIONS -DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS -DD3D8TO9NOLOG)
  objs=()
  for s in "${srcs[@]}"; do
    o="$out/$(echo "$s" | tr '/' '_').o"
    extra=()
    case "$s" in third_party/*) extra=(-w);; esac
    "$CXX" "${flags[@]}" "${extra[@]}" -c "$here/$s" -o "$o"
    objs+=("$o")
  done
  for s in third_party/minhook/src/buffer.c third_party/minhook/src/hook.c third_party/minhook/src/trampoline.c third_party/minhook/src/hde/hde64.c \
           third_party/minhook/src/hde/hde32.c; do
    o="$out/$(echo "$s" | tr '/' '_').o"; "$CC" -O1 -w -c "$here/$s" -o "$o"; objs+=("$o")
  done
  "$CC" -c "$here/src/hooks/VtableCheck.c" -o "$out/vtable.o"; objs+=("$out/vtable.o")
  thunks=thunks_x64.S; [ "$arch" = i686 ] && thunks=thunks_x86.S
  "$CC" -c "$here/src/proxy/$thunks" -o "$out/thunks.o"; objs+=("$out/thunks.o")
  "$CXX" -shared -o "$out/pushfps-native.dll" "${objs[@]}" "$here/src/proxy/exports.def" -static -ld3d11 -ld3dcompiler_47 -luser32 -lshell32 -lole32 \
         -lgdi32 -ladvapi32 -lmfuuid -luuid -Wl,--kill-at
  "$CXX" -std=c++20 -fsyntax-only "$here/tests/unit/WindowsHeadersTest.cpp"
  if [ "$arch" = x86_64 ]; then
    # The app, compiled and linked (a declared function nobody wrote is a link error, not a compile one).
    app=()
    for s in launcher/Install.cpp launcher/InstallFs.cpp launcher/Discover.cpp launcher/Hardware.cpp launcher/Main.cpp launcher/Update.cpp third_party/imgui/backends/imgui_impl_win32.cpp; do
      o="$out/app_$(echo "$s" | tr '/' '_').o"; extra=(); case "$s" in third_party/*) extra=(-w);; esac
      "$CXX" "${flags[@]}" "${extra[@]}" -DPFN_VERSION_COMMA=1,0,0,0 -c "$here/$s" -o "$o"; app+=("$o")
    done
    for o in "${objs[@]}"; do case "$o" in *third_party_imgui_imgui*|*imgui_impl_dx11*|*_core_Paths.cpp.o|*_core_SteamLookup.cpp.o|*_core_Log.cpp.o) app+=("$o");; esac; done
    "$CXX" -mwindows -municode -o "$out/app.exe" "${app[@]}" -static -ld3d11 -ld3dcompiler_47 -ldxgi -luser32 -lshell32 -lcomdlg32 -lversion -ldwmapi -ladvapi32 \
           -lole32 -luuid -lgdi32 -limm32 -lwinhttp -lbcrypt -lcrypt32
  fi
  echo "linked $out/pushfps-native.dll"
done
