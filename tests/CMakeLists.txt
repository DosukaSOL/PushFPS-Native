# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.

# Pure tests: the frame generation and HDR references, the settings file, the anti-cheat lists, pacing,
# Steam's files, the updater's rules, the install transaction, who owns a frame, AI picture enhancement's rules.
foreach(t FgReferenceTests HdrReferenceTests CoreTests SteamInfoTests UpdateTests UpdateTxTests FamilyTests ReportTests PresetTests QualityTests InstallTests EligibilityTests OwnershipTests EnhanceTests RecordTests ProfileTests FinderTests SourcesTests SessionTests OptimizerTests WindowsHeadersTest)
    add_executable(${t} unit/${t}.cpp)
    if(MSVC)
        target_compile_options(${t} PRIVATE /W4 /utf-8 /fp:precise)
    endif()
endforeach()

# The test games load dxgi.dll from their own folder, as a game does: PushFPS Native's when it is
# copied there, Windows' own otherwise.
add_executable(TestGame11 games/TestGame11.cpp)
target_link_libraries(TestGame11 PRIVATE d3d11 dxgi user32 d3dcompiler)
add_executable(TestGame12 games/TestGame12.cpp)
target_link_libraries(TestGame12 PRIVATE d3d12 dxgi user32)
add_executable(TestGame10 games/TestGame10.cpp)
target_link_libraries(TestGame10 PRIVATE d3d10_1 dxgi user32)
add_executable(ShareProbe10 games/ShareProbe10.cpp)
target_link_libraries(ShareProbe10 PRIVATE d3d10_1 d3d11 dxgi)
add_executable(TestGame9 games/TestGame9.cpp)
target_link_libraries(TestGame9 PRIVATE d3d9 user32)
# Direct3D 8, OpenGL and Vulkan: loaded by name at run time, as games do (no import library needed).
add_executable(TestGame8 games/TestGame8.cpp)
target_link_libraries(TestGame8 PRIVATE user32)
add_executable(TestGameGL games/TestGameGL.cpp)
target_link_libraries(TestGameGL PRIVATE opengl32 gdi32 user32)
add_executable(TestGameVk games/TestGameVk.cpp)
target_include_directories(TestGameVk PRIVATE ../third_party/vulkan/include)
target_link_libraries(TestGameVk PRIVATE user32)
# What a window's swapchain answers to a fixed list of calls: run alone and with PushFPS Native, and compared.
add_executable(SwapContract games/SwapContract.cpp)
target_link_libraries(SwapContract PRIVATE d3d11 d3d12 dxgi user32)
# The proxy itself, without a game: first calls from many threads at once, answers compared with System32's.
add_executable(ProxyProbe games/ProxyProbe.cpp)
add_executable(CheckFrames integration/CheckFrames.cpp)
add_executable(CheckEnhance integration/CheckEnhance.cpp)
add_executable(CheckRecording integration/CheckRecording.cpp)
target_link_libraries(CheckRecording PRIVATE mfplat mfreadwrite mfuuid ole32)
if(MSVC)
    foreach(t TestGame11 TestGame12 TestGame10 ShareProbe10 ProxyProbe SwapContract TestGame9 TestGame8 TestGameGL TestGameVk CheckFrames CheckEnhance CheckRecording)
        target_compile_options(${t} PRIVATE /utf-8 /W3)
        target_compile_definitions(${t} PRIVATE NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    endforeach()
endif()

# Another mod's dxgi.dll, for the test of keeping one (dxgi.chain.dll).
add_library(OtherMod SHARED games/OtherMod.cpp games/OtherMod.def games/OtherMod.rc)

# Stand-ins for NVIDIA's two files (the driver's NGX core and the model's file), under their real names in a
# folder of their own: AI picture enhancement's whole path runs on a build machine that has neither an NVIDIA
# card nor any file of NVIDIA's. 64-bit only, as the real files are.
if(MSVC AND NOT PFN_X86)
    set(PFN_FAKE_NGX_DIR "${CMAKE_CURRENT_BINARY_DIR}/fake-ngx")
    add_custom_command(OUTPUT "${PFN_SHADER_DIR}/fake_model_cs.h"
        COMMAND "${PFN_FXC}" /nologo /O3 /WX /Ges /T cs_5_0 /E main /Vn g_fake_model /Fh "${PFN_SHADER_DIR}/fake_model_cs.h"
                "${CMAKE_CURRENT_SOURCE_DIR}/games/fake_model.hlsl"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/games/fake_model.hlsl"
        COMMENT "fxc fake_model.hlsl")
    add_library(FakeNgxCore SHARED games/FakeNgxCore.cpp)
    add_library(FakeNgxModel SHARED games/FakeNgxModel.cpp "${PFN_SHADER_DIR}/fake_model_cs.h")
    target_include_directories(FakeNgxModel PRIVATE "${PFN_SHADER_DIR}")
    target_link_libraries(FakeNgxModel PRIVATE d3d12)
    set_target_properties(FakeNgxCore PROPERTIES OUTPUT_NAME _nvngx PREFIX "")
    set_target_properties(FakeNgxModel PROPERTIES OUTPUT_NAME nvngx_dlssnr PREFIX "")
    foreach(t FakeNgxCore FakeNgxModel)
        foreach(config Release Debug RelWithDebInfo MinSizeRel)
            string(TOUPPER ${config} upper)
            set_target_properties(${t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${upper} "${PFN_FAKE_NGX_DIR}")
        endforeach()
        target_compile_options(${t} PRIVATE /utf-8 /W3)
        target_compile_definitions(${t} PRIVATE NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    endforeach()
endif()
