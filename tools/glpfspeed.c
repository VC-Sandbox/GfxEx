/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* glpfspeed.c - GLPFSPEED.EXE <log> [w h]: which pixel formats does the OpenGL driver really draw in hardware?
 * For every double-buffered RGBA window format: a new window + context, then the time of glClear(color+depth) and of one
 * textured full-window quad, each finished with glFinish. A driver that silently falls back to the CPU still reports its
 * own renderer name; the times show it (milliseconds instead of microseconds). Every line is flushed to the disk. */
#include <windows.h>
#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>
static HANDLE g_log; static LARGE_INTEGER g_f;
static void out(const char *s) { DWORD w; WriteFile(g_log, s, lstrlenA(s), &w, NULL); FlushFileBuffers(g_log); }
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }
static DWORD us(LARGE_INTEGER a) { LARGE_INTEGER b; QueryPerformanceCounter(&b); return (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / g_f.QuadPart); }
static void quad(void)
{
    glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(-1, -1); glTexCoord2f(1, 0); glVertex2f(1, -1);
    glTexCoord2f(1, 1); glVertex2f(1, 1); glTexCoord2f(0, 1); glVertex2f(-1, 1); glEnd();
}
int main(int argc, char **argv)
{
    static unsigned char tex[64 * 64 * 4]; char l[400]; WNDCLASSA c; int f, n, w = argc > 3 ? atoi(argv[2]) : 854, h = argc > 3 ? atoi(argv[3]) : 480; HDC d0; PIXELFORMATDESCRIPTOR p;
    if (argc < 2) return 2;
    g_log = CreateFileA(argv[1], GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL); QueryPerformanceFrequency(&g_f);
    memset(&c, 0, sizeof(c)); c.lpfnWndProc = wp; c.hInstance = GetModuleHandleA(NULL); c.lpszClassName = "GLPF"; c.style = CS_OWNDC; RegisterClassA(&c);
    for (f = 0; f < 64 * 64 * 4; f++) tex[f] = (unsigned char)(f * 7);
    d0 = GetDC(NULL); wsprintfA(l, "desktop %dx%d %d bit, window %dx%d\r\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), GetDeviceCaps(d0, BITSPIXEL), w, h); out(l); ReleaseDC(NULL, d0);
    for (f = 1, n = 1; f <= n; f++) {
        HWND win = CreateWindowExA(0, "GLPF", "glpfspeed", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 60, 60, w, h, NULL, NULL, c.hInstance, NULL);
        HDC dc = GetDC(win); HGLRC rc; LARGE_INTEGER t; DWORD tc[3], tq[3], ts, i; GLuint id; MSG m;
        n = DescribePixelFormat(dc, f, sizeof(p), &p);
        if ((p.dwFlags & (PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER)) == (PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER) && p.iPixelType == PFD_TYPE_RGBA) {
            if (!SetPixelFormat(dc, f, &p) || !(rc = wglCreateContext(dc)) || !wglMakeCurrent(dc, rc)) { wsprintfA(l, "pf %2d: no context (error %lu)\r\n", f, GetLastError()); out(l); }
            else {
                glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex); glEnable(GL_TEXTURE_2D);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glFinish(); SwapBuffers(dc);
                for (i = 0; i < 3; i++) {
                    QueryPerformanceCounter(&t); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glFinish(); tc[i] = us(t);
                    QueryPerformanceCounter(&t); quad(); glFinish(); tq[i] = us(t);
                }
                QueryPerformanceCounter(&t); SwapBuffers(dc); glFinish(); ts = us(t);
                wsprintfA(l, "pf %2d: %s color %d alpha %d depth %d stencil %d accum %d aux %d swap%s | clear %lu %lu us, quad %lu %lu us, swap %lu us | %s\r\n", f,
                    p.dwFlags & PFD_GENERIC_FORMAT ? "GENERIC" : "driver ", p.cColorBits, p.cAlphaBits, p.cDepthBits, p.cStencilBits, p.cAccumBits, p.cAuxBuffers,
                    p.dwFlags & PFD_SWAP_COPY ? "copy" : p.dwFlags & PFD_SWAP_EXCHANGE ? "exch" : "-", tc[1], tc[2], tq[1], tq[2], ts, (const char *)glGetString(GL_RENDERER));
                out(l); wglMakeCurrent(NULL, NULL); wglDeleteContext(rc);
            }
        }
        ReleaseDC(win, dc); DestroyWindow(win); while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
    }
    out("done\r\n"); CloseHandle(g_log); return 0;
}
