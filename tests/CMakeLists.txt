# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.

# Pure tests: the frame generation and HDR references, the settings file, the anti-cheat lists, pacing,
# Steam's files.
foreach(t FgReferenceTests HdrReferenceTests CoreTests SteamInfoTests WindowsHeadersTest)
    add_executable(${t} unit/${t}.cpp)
    if(MSVC)
        target_compile_options(${t} PRIVATE /W4 /utf-8 /fp:precise)
    endif()
endforeach()

# The test games load dxgi.dll from their own folder, as a game does: PushFPS Native's when it is
# copied there, Windows' own otherwise.
add_executable(TestGame11 games/TestGame11.cpp)
target_link_libraries(TestGame11 PRIVATE d3d11 dxgi user32)
add_executable(TestGame12 games/TestGame12.cpp)
target_link_libraries(TestGame12 PRIVATE d3d12 dxgi user32)
add_executable(CheckFrames integration/CheckFrames.cpp)
if(MSVC)
    foreach(t TestGame11 TestGame12 CheckFrames)
        target_compile_options(${t} PRIVATE /utf-8 /W3)
        target_compile_definitions(${t} PRIVATE NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    endforeach()
endif()

# Another mod's dxgi.dll, for the test of keeping one (dxgi.chain.dll).
add_library(OtherMod SHARED games/OtherMod.cpp games/OtherMod.def games/OtherMod.rc)
