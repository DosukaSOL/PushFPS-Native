; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
; Jumps to the real dxgi.dll for every export PushFPS Native does not handle itself. The
; addresses are filled in by Proxy.cpp when the DLL loads (a missing one points at a stub).
EXTERN g_pfnRealProcs:QWORD

.code

pfn_ApplyCompatResolutionQuirking PROC
    jmp QWORD PTR [g_pfnRealProcs + 0]
pfn_ApplyCompatResolutionQuirking ENDP

pfn_CompatString PROC
    jmp QWORD PTR [g_pfnRealProcs + 8]
pfn_CompatString ENDP

pfn_CompatValue PROC
    jmp QWORD PTR [g_pfnRealProcs + 16]
pfn_CompatValue ENDP

pfn_DXGID3D10CreateDevice PROC
    jmp QWORD PTR [g_pfnRealProcs + 48]
pfn_DXGID3D10CreateDevice ENDP

pfn_DXGID3D10CreateLayeredDevice PROC
    jmp QWORD PTR [g_pfnRealProcs + 56]
pfn_DXGID3D10CreateLayeredDevice ENDP

pfn_DXGID3D10GetLayeredDeviceSize PROC
    jmp QWORD PTR [g_pfnRealProcs + 64]
pfn_DXGID3D10GetLayeredDeviceSize ENDP

pfn_DXGID3D10RegisterLayers PROC
    jmp QWORD PTR [g_pfnRealProcs + 72]
pfn_DXGID3D10RegisterLayers ENDP

pfn_DXGIDeclareAdapterRemovalSupport PROC
    jmp QWORD PTR [g_pfnRealProcs + 80]
pfn_DXGIDeclareAdapterRemovalSupport ENDP

pfn_DXGIDisableVBlankVirtualization PROC
    jmp QWORD PTR [g_pfnRealProcs + 88]
pfn_DXGIDisableVBlankVirtualization ENDP

pfn_DXGIDumpJournal PROC
    jmp QWORD PTR [g_pfnRealProcs + 96]
pfn_DXGIDumpJournal ENDP

pfn_DXGIGetDebugInterface1 PROC
    jmp QWORD PTR [g_pfnRealProcs + 104]
pfn_DXGIGetDebugInterface1 ENDP

pfn_DXGIReportAdapterConfiguration PROC
    jmp QWORD PTR [g_pfnRealProcs + 112]
pfn_DXGIReportAdapterConfiguration ENDP

pfn_DXGIRevertToSxS PROC
    jmp QWORD PTR [g_pfnRealProcs + 120]
pfn_DXGIRevertToSxS ENDP

pfn_PIXBeginCapture PROC
    jmp QWORD PTR [g_pfnRealProcs + 128]
pfn_PIXBeginCapture ENDP

pfn_PIXEndCapture PROC
    jmp QWORD PTR [g_pfnRealProcs + 136]
pfn_PIXEndCapture ENDP

pfn_PIXGetCaptureState PROC
    jmp QWORD PTR [g_pfnRealProcs + 144]
pfn_PIXGetCaptureState ENDP

pfn_SetAppCompatStringPointer PROC
    jmp QWORD PTR [g_pfnRealProcs + 152]
pfn_SetAppCompatStringPointer ENDP

pfn_UpdateHMDEmulationStatus PROC
    jmp QWORD PTR [g_pfnRealProcs + 160]
pfn_UpdateHMDEmulationStatus ENDP

END
