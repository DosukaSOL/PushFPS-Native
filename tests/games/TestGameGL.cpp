// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A small OpenGL "game" for the integration test: Scene.h's frames are drawn with glDrawPixels (OpenGL
// 1.1, so Windows' own software OpenGL runs it) and shown with SwapBuffers. With PushFPS Native's file
// beside it as opengl32.dll, SwapBuffers goes to PushFPS Native.
#include <windows.h>
#include <GL/gl.h>

#include "TestCommon.h"

int main(int argc, char** argv) {
    testgame::Args a = testgame::parse(argc, argv);
    HWND hwnd = testgame::window(a, L"PushFPS Native test game (OpenGL)");
    HDC dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    const int format = ChoosePixelFormat(dc, &pfd);
    if (!format || !SetPixelFormat(dc, format, &pfd)) return testgame::fail("SetPixelFormat", long(GetLastError()));
    HGLRC rc = wglCreateContext(dc);
    if (!rc || !wglMakeCurrent(dc, rc)) return testgame::fail("wglCreateContext", long(GetLastError()));
    glViewport(0, 0, a.width, a.height);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    std::vector<unsigned char> up(size_t(a.width) * a.height * 4);
    for (int k = 0; k < a.frames; ++k) {
        testgame::pump();
        const std::vector<unsigned char> px = testgame::frame(a, k);
        // OpenGL's first row is the bottom one.
        for (int y = 0; y < a.height; ++y)
            std::memcpy(up.data() + size_t(a.height - 1 - y) * a.width * 4, px.data() + size_t(y) * a.width * 4, size_t(a.width) * 4);
        glRasterPos2f(-1.0f, -1.0f);
        glDrawPixels(a.width, a.height, GL_RGBA, GL_UNSIGNED_BYTE, up.data());
        if (!SwapBuffers(dc)) return testgame::fail("SwapBuffers", long(GetLastError()));
    }
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(rc);
    ReleaseDC(hwnd, dc);
    std::printf("OK %d frames shown\n", a.frames);
    return 0;
}
