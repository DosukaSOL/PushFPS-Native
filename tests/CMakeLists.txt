# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.

# Pure tests: the frame generation and HDR references, the settings file, the anti-cheat lists, pacing,
# Steam's files, the updater's rules, the install transaction.
foreach(t FgReferenceTests HdrReferenceTests CoreTests SteamInfoTests UpdateTests InstallTests EligibilityTests OwnershipTests WindowsHeadersTest)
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
# The proxy itself, without a game: first calls from many threads at once, answers compared with System32's.
add_executable(ProxyProbe games/ProxyProbe.cpp)
add_executable(CheckFrames integration/CheckFrames.cpp)
add_executable(CheckRecording integration/CheckRecording.cpp)
target_link_libraries(CheckRecording PRIVATE mfplat mfreadwrite mfuuid ole32)
if(MSVC)
    foreach(t TestGame11 TestGame12 TestGame10 ShareProbe10 ProxyProbe TestGame9 TestGame8 TestGameGL TestGameVk CheckFrames CheckRecording)
        target_compile_options(${t} PRIVATE /utf-8 /W3)
        target_compile_definitions(${t} PRIVATE NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    endforeach()
endif()

# Another mod's dxgi.dll, for the test of keeping one (dxgi.chain.dll).
add_library(OtherMod SHARED games/OtherMod.cpp games/OtherMod.def games/OtherMod.rc)
