// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Hardware.h"

#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "../src/core/Paths.h"
#include "../src/enhance/EnhanceRules.h"

namespace pfn::launcher {

optimize::Pc readPc() {
    using Microsoft::WRL::ComPtr;
    optimize::Pc pc;

    // The main screen as Windows drives it now.
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode)) {
        pc.screenWidth = mode.dmPelsWidth;
        pc.screenHeight = mode.dmPelsHeight;
        if (mode.dmDisplayFrequency > 1) pc.refreshHz = float(mode.dmDisplayFrequency);
    }
    const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);

    // The graphics card: the one with the most memory of its own that is a real card (a PC with a card
    // and a processor's own graphics runs its games on the card). And the main screen's HDR state, from
    // whichever card it hangs on.
    ComPtr<IDXGIFactory1> factory;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        SIZE_T most = 0;
        for (UINT a = 0; a < 16; ++a) {
            ComPtr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 d{};
            if (!adapter || FAILED(adapter->GetDesc1(&d))) continue;
            if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && (pc.card.empty() || d.DedicatedVideoMemory > most)) {
                most = d.DedicatedVideoMemory;
                pc.card = paths::narrow(d.Description);
                pc.vendor = d.VendorId;
                pc.memoryMb = unsigned(d.DedicatedVideoMemory >> 20);
                pc.rtxGeneration = enhance::rtxGeneration(d.VendorId, d.Description);
            }
            for (UINT o = 0; o < 16; ++o) {
                ComPtr<IDXGIOutput> output;
                if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;
                ComPtr<IDXGIOutput6> o6;
                DXGI_OUTPUT_DESC1 od{};
                if (!output || FAILED(output.As(&o6)) || FAILED(o6->GetDesc1(&od)) || od.Monitor != primary) continue;
                pc.hdrOn = od.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                pc.peakNits = od.MaxLuminance;
            }
        }
    }

    // The processor and the memory.
    pc.threads = int(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    wchar_t name[256] = {};
    DWORD size = sizeof name - sizeof(wchar_t);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, name, &size) == ERROR_SUCCESS) {
        std::string n = paths::narrow(name);
        while (!n.empty() && n.back() == ' ') n.pop_back();
        size_t first = 0;
        while (first < n.size() && n[first] == ' ') ++first;
        pc.processor = n.substr(first);
    }
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof memory;
    if (GlobalMemoryStatusEx(&memory)) pc.ramMb = unsigned(memory.ullTotalPhys >> 20);
    return pc;
}

}  // namespace pfn::launcher
