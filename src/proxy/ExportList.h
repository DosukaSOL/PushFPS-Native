// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Generated with dxgi.def and thunks.asm: the order is the index into g_pfnRealProcs.
#pragma once

namespace pfn::proxy {

inline constexpr const char* kExports[] = {
    "ApplyCompatResolutionQuirking",
    "CompatString",
    "CompatValue",
    "CreateDXGIFactory",
    "CreateDXGIFactory1",
    "CreateDXGIFactory2",
    "DXGID3D10CreateDevice",
    "DXGID3D10CreateLayeredDevice",
    "DXGID3D10GetLayeredDeviceSize",
    "DXGID3D10RegisterLayers",
    "DXGIDeclareAdapterRemovalSupport",
    "DXGIDisableVBlankVirtualization",
    "DXGIDumpJournal",
    "DXGIGetDebugInterface1",
    "DXGIReportAdapterConfiguration",
    "DXGIRevertToSxS",
    "PIXBeginCapture",
    "PIXEndCapture",
    "PIXGetCaptureState",
    "SetAppCompatStringPointer",
    "UpdateHMDEmulationStatus",
};
inline constexpr int kExportCount = int(sizeof(kExports) / sizeof(kExports[0]));
inline constexpr int kIndexCreateDXGIFactory = 3;
inline constexpr int kIndexCreateDXGIFactory1 = 4;
inline constexpr int kIndexCreateDXGIFactory2 = 5;

}  // namespace pfn::proxy
