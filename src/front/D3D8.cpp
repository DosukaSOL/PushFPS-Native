// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// As d3d8.dll: a Direct3D 8 game goes through d3d8to9 (third_party/d3d8to9, BSD 2-clause), which
// turns every Direct3D 8 call into a Direct3D 9 one, and so through the same path as a Direct3D 9 game
// (src/front/D3D9.cpp). Direct3D 8 shaders are turned into Direct3D 9 shaders as text, which needs an
// assembler: D3DX 9 (d3dx9_43.dll, from the DirectX End-User Runtime many games install), or else
// Windows' own D3DCompiler_47. Without either, the game gets Windows' own Direct3D 8, untouched.
#include <windows.h>
#include <d3dcompiler.h>

#include "../core/Log.h"
#include "../hooks/Hooks.h"
#include "../proxy/ExportList.h"
#include "../proxy/Proxy.h"
#include "D3D9.h"
#include "d3d8to9.hpp"
#include "d3dx9.hpp"

// What d3d8to9 calls for shaders and format-converting copies (its own entry point is not used).
PFN_D3DXAssembleShader D3DXAssembleShader = nullptr;
PFN_D3DXDisassembleShader D3DXDisassembleShader = nullptr;
PFN_D3DXLoadSurfaceFromSurface D3DXLoadSurfaceFromSurface = nullptr;

namespace {

using Create8Fn = IDirect3D8*(WINAPI*)(UINT);
using DisassembleFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, UINT, LPCSTR, ID3DBlob**);
using AssembleFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, UINT, ID3DBlob**, ID3DBlob**);
DisassembleFn g_disassemble = nullptr;
AssembleFn g_assemble = nullptr;

// The size of a Direct3D 8/9 shader: tokens up to and with the end token (comments are skipped by
// their length). Bounded, so a broken shader cannot run away.
SIZE_T shaderBytes(const DWORD* code) {
    if (!code) return 0;
    for (SIZE_T i = 1; i < 65536;) {
        const DWORD t = code[i];
        if (t == 0x0000FFFF) return (i + 1) * sizeof(DWORD);
        if ((t & 0xFFFF) == 0xFFFE) i += 1 + ((t >> 16) & 0x7FFF);     // a comment and its length
        else ++i;
    }
    return 0;
}

// D3DCompiler_47 in D3DX's place: an ID3DBlob is laid out as an ID3DXBuffer (pointer and size).
HRESULT WINAPI disassembleWithCompiler(const DWORD* shader, BOOL, LPCSTR comments, LPD3DXBUFFER* out) {
    const SIZE_T size = shaderBytes(shader);
    if (!size || !out) return D3DERR_INVALIDCALL;
    return g_disassemble(shader, size, 0, comments, reinterpret_cast<ID3DBlob**>(out));
}

HRESULT WINAPI assembleWithCompiler(LPCSTR src, UINT length, const D3DXMACRO* defines, LPD3DXINCLUDE include, DWORD flags, LPD3DXBUFFER* shader,
                                    LPD3DXBUFFER* errors) {
    return g_assemble(src, length, nullptr, reinterpret_cast<const D3D_SHADER_MACRO*>(defines), reinterpret_cast<ID3DInclude*>(include),
                      flags & (D3DXASM_DEBUG | D3DXASM_SKIPVALIDATION), reinterpret_cast<ID3DBlob**>(shader), reinterpret_cast<ID3DBlob**>(errors));
}

HMODULE loadSystem(const wchar_t* file) {
    // System32 first (where the DirectX End-User Runtime puts D3DX), then beside the game.
    HMODULE m = LoadLibraryExW(file, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return m ? m : LoadLibraryExW(file, nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
}

bool loadAssembler() {
    if (D3DXAssembleShader && D3DXDisassembleShader) return true;
    if (HMODULE d3dx = loadSystem(L"d3dx9_43.dll")) {
        D3DXAssembleShader = reinterpret_cast<PFN_D3DXAssembleShader>(GetProcAddress(d3dx, "D3DXAssembleShader"));
        D3DXDisassembleShader = reinterpret_cast<PFN_D3DXDisassembleShader>(GetProcAddress(d3dx, "D3DXDisassembleShader"));
        D3DXLoadSurfaceFromSurface = reinterpret_cast<PFN_D3DXLoadSurfaceFromSurface>(GetProcAddress(d3dx, "D3DXLoadSurfaceFromSurface"));
        if (D3DXAssembleShader && D3DXDisassembleShader) { PFN_LOG("Direct3D 8: shaders through D3DX 9 (d3dx9_43.dll)"); return true; }
    }
    if (HMODULE compiler = loadSystem(L"d3dcompiler_47.dll")) {
        g_disassemble = reinterpret_cast<DisassembleFn>(GetProcAddress(compiler, "D3DDisassemble"));
        g_assemble = reinterpret_cast<AssembleFn>(GetProcAddress(compiler, "D3DAssemble"));
        if (g_disassemble && g_assemble) {
            D3DXDisassembleShader = &disassembleWithCompiler;
            D3DXAssembleShader = &assembleWithCompiler;
            PFN_LOG("Direct3D 8: shaders through D3DCompiler_47 (D3DX 9 is not installed)");
            return true;
        }
    }
    return false;
}

}  // namespace

extern "C" IDirect3D8* WINAPI pfn_Direct3DCreate8(UINT sdkVersion) {
    auto real = reinterpret_cast<Create8Fn>(pfn::proxy::realProc(pfn::proxy::index::Direct3DCreate8));
    if (!pfn::hooks::decide()) return real(sdkVersion);
    if (pfn::proxy::chained()) {
        PFN_LOG("off for Direct3D 8: another mod's d3d8.dll beside the game takes it (kept as d3d8.chain.dll)");
        return real(sdkVersion);
    }
    if (!loadAssembler()) {
        PFN_LOG("off for Direct3D 8: neither D3DX 9 (DirectX End-User Runtime) nor D3DCompiler_47 can turn its shaders into Direct3D 9 ones");
        return real(sdkVersion);
    }
    IDirect3D9* d3d = pfn::d3d9::create(D3D_SDK_VERSION);
    if (!d3d) return real(sdkVersion);
    PFN_LOG("Direct3D 8: through d3d8to9 to Direct3D 9");
    return new Direct3D8(d3d);
}
