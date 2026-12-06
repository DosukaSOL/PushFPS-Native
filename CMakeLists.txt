# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
cmake_minimum_required(VERSION 3.24)
project(PushFPSNative VERSION 1.1.90 LANGUAGES C CXX)

set(PFN_VERSION_STRING "${PROJECT_VERSION}" CACHE STRING "The version shown and stamped into the files")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no runtime DLL to install beside a game

# One DLL per architecture: 64-bit games get the x64 build, 32-bit games (most Direct3D 8 and 9 games,
# and many older Direct3D 10 and 11 ones) the x86 build.
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(PFN_X86 OFF)
else()
    set(PFN_X86 ON)
endif()

option(PFN_BUILD_TESTS "Build the unit tests and the test games" ON)
option(PFN_BUILD_LAUNCHER "Build the PushFPS Native app" ON)

# ---------------------------------------------------------------------------------------------
# Shaders: compiled with fxc to Direct3D 11 bytecode, included as byte arrays.
if(MSVC)
    file(GLOB _fxc_candidates "C:/Program Files (x86)/Windows Kits/10/bin/10.*/x64/fxc.exe")
    list(SORT _fxc_candidates COMPARE NATURAL ORDER DESCENDING)
    find_program(PFN_FXC NAMES fxc HINTS ${_fxc_candidates})
    if(_fxc_candidates AND NOT PFN_FXC)
        list(GET _fxc_candidates 0 PFN_FXC)
    endif()
    if(NOT PFN_FXC)
        message(FATAL_ERROR "fxc.exe (Windows SDK) was not found")
    endif()
endif()

set(PFN_SHADER_DIR "${CMAKE_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${PFN_SHADER_DIR}")
set(PFN_SHADER_HEADERS "")
function(pfn_shader file entry profile name)
    set(out "${PFN_SHADER_DIR}/${name}.h")
    set(src "${CMAKE_SOURCE_DIR}/src/shaders/${file}")
    if(MSVC)
        add_custom_command(OUTPUT "${out}"
            COMMAND "${PFN_FXC}" /nologo /O3 /WX /Ges /T ${profile} /E ${entry} /Vn ${ARGV4} /Fh "${out}" "${src}"
            DEPENDS "${src}" "${CMAKE_SOURCE_DIR}/src/shaders/fg_common.hlsli" "${CMAKE_SOURCE_DIR}/src/shaders/enh_common.hlsli"
            COMMENT "fxc ${file} ${entry}")
    else()
        add_custom_command(OUTPUT "${out}"
            COMMAND ${CMAKE_COMMAND} -DSRC=${src} -DENTRY=${entry} -DPROFILE=${profile} -DVAR=${ARGV4} -DOUT=${out}
                    -P "${CMAKE_SOURCE_DIR}/scripts/stub_shader.cmake"
            DEPENDS "${src}")
    endif()
    set(PFN_SHADER_HEADERS ${PFN_SHADER_HEADERS} "${out}" PARENT_SCOPE)
endfunction()

pfn_shader(fg_luma.hlsl main cs_5_0 fg_luma_cs g_fg_luma)
pfn_shader(fg_down.hlsl main cs_5_0 fg_down_cs g_fg_down)
pfn_shader(fg_stats.hlsl main cs_5_0 fg_stats_cs g_fg_stats)
pfn_shader(fg_motion.hlsl main cs_5_0 fg_motion_cs g_fg_motion)
pfn_shader(fg_cut.hlsl main cs_5_0 fg_cut_cs g_fg_cut)
pfn_shader(fg_median.hlsl main cs_5_0 fg_median_cs g_fg_median)
pfn_shader(fg_still.hlsl main cs_5_0 fg_still_cs g_fg_still)
pfn_shader(fg_interp.hlsl main cs_5_0 fg_interp_cs g_fg_interp)
pfn_shader(present.hlsl VSMain vs_5_0 present_vs g_present_vs)
pfn_shader(present.hlsl PSMain ps_5_0 present_ps g_present_ps)
pfn_shader(present.hlsl PSOverlay ps_5_0 present_overlay_ps g_present_overlay_ps)
pfn_shader(rec_compose.hlsl main cs_5_0 rec_compose_cs g_rec_compose)
pfn_shader(depth_copy.hlsl VSMain vs_4_0 depth_copy_vs g_depth_copy_vs)
pfn_shader(depth_copy.hlsl PSMain ps_4_0 depth_copy_ps g_depth_copy_ps)
pfn_shader(enh_encode.hlsl main cs_5_0 enh_encode_cs g_enh_encode)
pfn_shader(enh_decode.hlsl main cs_5_0 enh_decode_cs g_enh_decode)
pfn_shader(enh_compose.hlsl main cs_5_0 enh_compose_cs g_enh_compose)
pfn_shader(enh_motion.hlsl main cs_5_0 enh_motion_cs g_enh_motion)
add_custom_target(pfn_shaders DEPENDS ${PFN_SHADER_HEADERS})

# ---------------------------------------------------------------------------------------------
# Third-party code (in the repository, unchanged; see THIRD_PARTY_NOTICES.md)
add_library(pfn_minhook STATIC
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde32.c
    third_party/minhook/src/hde/hde64.c)
target_include_directories(pfn_minhook PUBLIC third_party/minhook/include)

add_library(pfn_imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_dx11.cpp)
target_include_directories(pfn_imgui PUBLIC third_party/imgui third_party/imgui/backends)
target_compile_definitions(pfn_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)

# ---------------------------------------------------------------------------------------------
# The DLL: copied beside a game as dxgi.dll, d3d9.dll, d3d8.dll, opengl32.dll or vulkan-1.dll.
set(PFN_DLL_SOURCES
    src/core/Log.cpp
    src/core/Paths.cpp
    src/core/SteamLookup.cpp
    src/proxy/Proxy.cpp
    src/hooks/VtableCheck.c
    src/front/Dxgi.cpp
    src/front/D3D9.cpp
    src/front/D3D8.cpp
    src/front/OpenGL.cpp
    src/front/Vulkan.cpp
    src/front/Common.cpp
    src/front/Copier12.cpp
    src/record/Encoder.cpp
    src/record/SoundCapture.cpp
    src/record/Labels.cpp
    src/record/Recorder.cpp
    src/hooks/Hooks.cpp
    src/engine/Engine.cpp
    src/engine/FgPipeline.cpp
    src/engine/PresentPass.cpp
    src/engine/Overlay.cpp
    src/engine/Ui.cpp
    src/engine/Input.cpp
    src/engine/Store.cpp
    src/engine/TestDump.cpp
    src/enhance/NgxRuntime.cpp
    src/enhance/Enhancer.cpp
    src/swapchain/SwapChainProxy.cpp
    src/swapchain/GameSide11.cpp
    src/swapchain/GameSide12.cpp
    src/swapchain/GameSide10.cpp
    src/proxy/exports.def
    resources/dll.rc)
if(PFN_X86)
    set(PFN_THUNKS src/proxy/thunks_x86)
else()
    set(PFN_THUNKS src/proxy/thunks_x64)
endif()
if(MSVC)
    enable_language(ASM_MASM)
    list(APPEND PFN_DLL_SOURCES ${PFN_THUNKS}.asm)
    if(PFN_X86)
        set_source_files_properties(${PFN_THUNKS}.asm PROPERTIES COMPILE_OPTIONS "/safeseh")
    endif()
else()
    enable_language(ASM)
    list(APPEND PFN_DLL_SOURCES ${PFN_THUNKS}.S)
endif()
# d3d8to9 (BSD 2-clause, third_party/d3d8to9): Direct3D 8 games through Direct3D 9. Its own entry point is
# replaced by src/front/D3D8.cpp, and it writes no log file (D3D8TO9NOLOG).
set(PFN_D3D8TO9_SOURCES
    third_party/d3d8to9/d3d8to9_base.cpp
    third_party/d3d8to9/d3d8to9_device.cpp
    third_party/d3d8to9/d3d8to9_index_buffer.cpp
    third_party/d3d8to9/d3d8to9_surface.cpp
    third_party/d3d8to9/d3d8to9_swap_chain.cpp
    third_party/d3d8to9/d3d8to9_texture.cpp
    third_party/d3d8to9/d3d8to9_vertex_buffer.cpp
    third_party/d3d8to9/d3d8to9_volume.cpp
    third_party/d3d8to9/d3d8types.cpp
    third_party/d3d8to9/interface_query.cpp)
list(APPEND PFN_DLL_SOURCES ${PFN_D3D8TO9_SOURCES})
if(MSVC)
    set_source_files_properties(${PFN_D3D8TO9_SOURCES} PROPERTIES COMPILE_OPTIONS "/W0")
endif()
add_library(pushfps_native SHARED ${PFN_DLL_SOURCES})
add_dependencies(pushfps_native pfn_shaders)
set_target_properties(pushfps_native PROPERTIES OUTPUT_NAME pushfps-native PREFIX "")
target_include_directories(pushfps_native PRIVATE "${PFN_SHADER_DIR}" src third_party/vulkan/include third_party/d3d8to9)
target_compile_definitions(pushfps_native PRIVATE PFN_VERSION_STRING="${PFN_VERSION_STRING}" UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN D3D8TO9NOLOG
                           PFN_VERSION_COMMA=${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0)
# Never dxgi.lib, d3d9.lib, opengl32.lib or vulkan-1.lib: this DLL stands in for them, and an import of
# itself would resolve to itself. Their functions are looked up in System32's own files at run time.
target_link_libraries(pushfps_native PRIVATE pfn_minhook pfn_imgui d3d11 d3dcompiler user32 shell32 ole32 gdi32 advapi32 mfuuid uuid)
if(MSVC)
    target_compile_options(pushfps_native PRIVATE /W4 /permissive- /guard:cf /Zi /EHsc /utf-8)
    target_link_options(pushfps_native PRIVATE /GUARD:CF /DEBUG /OPT:REF /OPT:ICF /DYNAMICBASE /NXCOMPAT)
    if(PFN_X86)
        target_link_options(pushfps_native PRIVATE /SAFESEH /LARGEADDRESSAWARE)
    else()
        target_link_options(pushfps_native PRIVATE /HIGHENTROPYVA /CETCOMPAT)
    endif()
    target_compile_options(pfn_imgui PRIVATE /utf-8)
endif()

if(PFN_BUILD_LAUNCHER)
    add_subdirectory(launcher)
endif()
if(PFN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
