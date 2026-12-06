/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
 *
 * The vtable indices the depth hooks use (src/swapchain/DepthCapture.h), checked at build time against
 * the C layout of the Windows headers: a wrong index here is a compile error, never a hook on the wrong
 * function. No code. */
#define CINTERFACE
#include <stddef.h>
#include <d3d11.h>

#define PFN_CHECK(T, m, n) typedef char pfn_check_##T##_##m[(offsetof(T##Vtbl, m) == (n) * sizeof(void*)) ? 1 : -1];
PFN_CHECK(ID3D11DeviceContext, DrawIndexed, 12)
PFN_CHECK(ID3D11DeviceContext, Draw, 13)
PFN_CHECK(ID3D11DeviceContext, DrawIndexedInstanced, 20)
PFN_CHECK(ID3D11DeviceContext, DrawInstanced, 21)
PFN_CHECK(ID3D11DeviceContext, OMSetRenderTargets, 33)
PFN_CHECK(ID3D11DeviceContext, OMSetRenderTargetsAndUnorderedAccessViews, 34)
PFN_CHECK(ID3D11DeviceContext, DrawAuto, 38)
PFN_CHECK(ID3D11DeviceContext, DrawIndexedInstancedIndirect, 39)
PFN_CHECK(ID3D11DeviceContext, DrawInstancedIndirect, 40)
PFN_CHECK(ID3D11DeviceContext, ClearDepthStencilView, 53)
PFN_CHECK(ID3D11DeviceContext, ClearState, 110)

int pfn_vtable_check_unused;
