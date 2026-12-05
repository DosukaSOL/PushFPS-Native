# SPDX-License-Identifier: GPL-3.0-or-later
# The same jumps as thunks.asm for a GNU toolchain (local syntax checks only; releases use MSVC).
.intel_syntax noprefix
.text
.globl pfn_ApplyCompatResolutionQuirking
pfn_ApplyCompatResolutionQuirking:
    jmp QWORD PTR [rip + g_pfnRealProcs + 0]
.globl pfn_CompatString
pfn_CompatString:
    jmp QWORD PTR [rip + g_pfnRealProcs + 8]
.globl pfn_CompatValue
pfn_CompatValue:
    jmp QWORD PTR [rip + g_pfnRealProcs + 16]
.globl pfn_DXGID3D10CreateDevice
pfn_DXGID3D10CreateDevice:
    jmp QWORD PTR [rip + g_pfnRealProcs + 48]
.globl pfn_DXGID3D10CreateLayeredDevice
pfn_DXGID3D10CreateLayeredDevice:
    jmp QWORD PTR [rip + g_pfnRealProcs + 56]
.globl pfn_DXGID3D10GetLayeredDeviceSize
pfn_DXGID3D10GetLayeredDeviceSize:
    jmp QWORD PTR [rip + g_pfnRealProcs + 64]
.globl pfn_DXGID3D10RegisterLayers
pfn_DXGID3D10RegisterLayers:
    jmp QWORD PTR [rip + g_pfnRealProcs + 72]
.globl pfn_DXGIDeclareAdapterRemovalSupport
pfn_DXGIDeclareAdapterRemovalSupport:
    jmp QWORD PTR [rip + g_pfnRealProcs + 80]
.globl pfn_DXGIDisableVBlankVirtualization
pfn_DXGIDisableVBlankVirtualization:
    jmp QWORD PTR [rip + g_pfnRealProcs + 88]
.globl pfn_DXGIDumpJournal
pfn_DXGIDumpJournal:
    jmp QWORD PTR [rip + g_pfnRealProcs + 96]
.globl pfn_DXGIGetDebugInterface1
pfn_DXGIGetDebugInterface1:
    jmp QWORD PTR [rip + g_pfnRealProcs + 104]
.globl pfn_DXGIReportAdapterConfiguration
pfn_DXGIReportAdapterConfiguration:
    jmp QWORD PTR [rip + g_pfnRealProcs + 112]
.globl pfn_DXGIRevertToSxS
pfn_DXGIRevertToSxS:
    jmp QWORD PTR [rip + g_pfnRealProcs + 120]
.globl pfn_PIXBeginCapture
pfn_PIXBeginCapture:
    jmp QWORD PTR [rip + g_pfnRealProcs + 128]
.globl pfn_PIXEndCapture
pfn_PIXEndCapture:
    jmp QWORD PTR [rip + g_pfnRealProcs + 136]
.globl pfn_PIXGetCaptureState
pfn_PIXGetCaptureState:
    jmp QWORD PTR [rip + g_pfnRealProcs + 144]
.globl pfn_SetAppCompatStringPointer
pfn_SetAppCompatStringPointer:
    jmp QWORD PTR [rip + g_pfnRealProcs + 152]
.globl pfn_UpdateHMDEmulationStatus
pfn_UpdateHMDEmulationStatus:
    jmp QWORD PTR [rip + g_pfnRealProcs + 160]
