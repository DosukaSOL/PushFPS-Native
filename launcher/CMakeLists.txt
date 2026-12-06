# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
add_library(pfn_imgui_win32 STATIC ${CMAKE_SOURCE_DIR}/third_party/imgui/backends/imgui_impl_win32.cpp)
target_link_libraries(pfn_imgui_win32 PUBLIC pfn_imgui)
add_executable(pushfps_native_app WIN32 Main.cpp Install.cpp InstallFs.cpp Discover.cpp Hardware.cpp Update.cpp ${CMAKE_SOURCE_DIR}/src/core/Paths.cpp ${CMAKE_SOURCE_DIR}/src/core/SteamLookup.cpp app.rc)
set_target_properties(pushfps_native_app PROPERTIES OUTPUT_NAME "PushFPS Native")
target_include_directories(pushfps_native_app PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(pushfps_native_app PRIVATE PFN_VERSION_STRING="${PFN_VERSION_STRING}" UNICODE _UNICODE NOMINMAX
                           PFN_VERSION_COMMA=${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0)
target_link_libraries(pushfps_native_app PRIVATE pfn_imgui_win32 d3d11 d3dcompiler dxgi user32 gdi32 shell32 comdlg32 version dwmapi advapi32 ole32 uuid winhttp bcrypt crypt32)
if(MSVC)
    target_compile_options(pushfps_native_app PRIVATE /W4 /permissive- /utf-8 /guard:cf /EHsc)
    target_link_options(pushfps_native_app PRIVATE /GUARD:CF /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /CETCOMPAT /MANIFEST:NO)
    target_compile_options(pfn_imgui_win32 PRIVATE /utf-8)
endif()
