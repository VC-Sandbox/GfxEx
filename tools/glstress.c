/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* glstress.c - GLSTRESS.EXE <secs> <log> [tris]: a GPU load like a block game's world view, for telling a GPU/driver
 * freeze from a program bug. Opens a 1024x768 OpenGL window and draws, every frame, <tris> (default 200000) textured,
 * depth-tested, fogged triangles from a vertex buffer object (GL_ARB_vertex_buffer_object; plain vertex arrays without
 * it), plus a blended layer. Every 10 s it appends "t=<s> frames=<n> fps=<x>" to <log> and flushes it to the disk
 * (FlushFileBuffers), so the last line written survives a hard freeze. Exit code 0 after <secs>.
 * Windows 4.0 program, OPENGL32 + GDI32 + USER32 + KERNEL32 only. */
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GL_ARRAY_BUFFER_ARB 0x8892
#define GL_STATIC_DRAW_ARB  0x88E4
typedef void (APIENTRY *PGENB)(GLsizei, GLuint *);
typedef void (APIENTRY *PBINDB)(GLenum, GLuint);
typedef void (APIENTRY *PDATAB)(GLenum, ptrdiff_t, const void *, GLenum);

static HANDLE g_log;
static void logline(const char *s)
{
    DWORD w;
    WriteFile(g_log, s, (DWORD)strlen(s), &w, NULL);
    FlushFileBuffers(g_log);
}
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_CLOSE) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h, m, w, l);
}
typedef struct { float u, v, x, y, z; } VTX;

int main(int argc, char **argv)
{
    int secs = argc > 1 ? atoi(argv[1]) : 600, ntri = argc > 3 ? atoi(argv[3]) : 200000, i, frames = 0, vbo_ok;
    const char *mode = argc > 4 ? argv[4] : "vbo";   /* vbo: buffer object; va: plain vertex arrays; dl: display list */
    GLuint list = 0;
    char line[256]; WNDCLASSA c; HWND h; HDC dc; HGLRC rc; PIXELFORMATDESCRIPTOR pfd; MSG msg;
    DWORD t0, tlast; int flast = 0; VTX *v; unsigned char *tex; GLuint id, buf = 0; const char *ext;
    PGENB genb; PBINDB bindb; PDATAB datab;
    if (argc < 3) return 2;
    g_log = CreateFileA(argv[2], GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (g_log == INVALID_HANDLE_VALUE) return 3;
    memset(&c, 0, sizeof(c)); c.lpfnWndProc = wp; c.hInstance = GetModuleHandleA(NULL); c.lpszClassName = "GLSTRESS";
    c.style = CS_OWNDC; c.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    RegisterClassA(&c);
    h = CreateWindowExA(0, "GLSTRESS", "glstress", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VISIBLE,
                        40, 40, 1024, 768, NULL, NULL, c.hInstance, NULL);
    dc = GetDC(h);
    memset(&pfd, 0, sizeof(pfd)); pfd.nSize = sizeof(pfd); pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32; pfd.cDepthBits = 24;
    SetPixelFormat(dc, ChoosePixelFormat(dc, &pfd), &pfd);
    rc = wglCreateContext(dc); wglMakeCurrent(dc, rc);
    sprintf(line, "glstress: %d s, %d triangles/frame, %s / %s\r\n", secs, ntri, (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    logline(line);

    /* a 256x256 RGBA checker texture with mipmaps (like a block atlas) */
    tex = malloc(256 * 256 * 4);
    for (i = 0; i < 256 * 256; i++) { int x = i & 255, y = i >> 8, k = ((x >> 4) ^ (y >> 4)) & 1;
        tex[i * 4] = k ? 200 : 60; tex[i * 4 + 1] = k ? 160 : 120; tex[i * 4 + 2] = (unsigned char)(x ^ y); tex[i * 4 + 3] = 255; }
    glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);

    /* a field of small triangles at random depths */
    v = malloc(sizeof(VTX) * 3 * ntri);
    srand(7);
    for (i = 0; i < ntri; i++) {
        float x = (rand() % 2000) / 100.0f - 10, y = (rand() % 1200) / 100.0f - 6, z = -2 - (rand() % 3000) / 100.0f; int k;
        for (k = 0; k < 3; k++) { VTX *p = &v[i * 3 + k];
            p->x = x + (k == 1 ? 0.4f : 0); p->y = y + (k == 2 ? 0.4f : 0); p->z = z;
            p->u = (k == 1 ? 1.f : 0.f) + (i & 15) / 16.f; p->v = (k == 2 ? 1.f : 0.f); }
    }
    ext = (const char *)glGetString(GL_EXTENSIONS);
    genb = (PGENB)(void *)wglGetProcAddress("glGenBuffersARB"); bindb = (PBINDB)(void *)wglGetProcAddress("glBindBufferARB");
    datab = (PDATAB)(void *)wglGetProcAddress("glBufferDataARB");
    vbo_ok = !strcmp(mode, "vbo") && ext && strstr(ext, "GL_ARB_vertex_buffer_object") && genb && bindb && datab;
    if (vbo_ok) { genb(1, &buf); bindb(GL_ARRAY_BUFFER_ARB, buf); datab(GL_ARRAY_BUFFER_ARB, sizeof(VTX) * 3 * ntri, v, GL_STATIC_DRAW_ARB); }
    sprintf(line, "mode %s, vertex buffer object: %s\r\n", mode, vbo_ok ? "yes" : "no"); logline(line);

    glEnable(GL_TEXTURE_2D); glEnable(GL_DEPTH_TEST); glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR); glFogf(GL_FOG_START, 5); glFogf(GL_FOG_END, 32);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.5, 0.5, -0.375, 0.375, 1, 40);
    glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    if (vbo_ok) { glInterleavedArrays(GL_T2F_V3F, 0, (void *)0); }
    else glInterleavedArrays(GL_T2F_V3F, 0, v);
    if (!strcmp(mode, "dl")) {             /* the driver keeps the geometry in its own format */
        list = glGenLists(1); glNewList(list, GL_COMPILE); glDrawArrays(GL_TRIANGLES, 0, 3 * ntri); glEndList();
    }

    t0 = tlast = GetTickCount();
    for (;;) {
        DWORD now;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) goto done; TranslateMessage(&msg); DispatchMessageA(&msg); }
        glClearColor(0.5f, 0.7f, 1.0f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glRotatef((float)(frames % 360) * 0.25f, 0, 1, 0);
        glDisable(GL_BLEND); if (list) glCallList(list); else glDrawArrays(GL_TRIANGLES, 0, 3 * ntri);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glColor4f(1, 1, 1, 0.5f);
        glDrawArrays(GL_TRIANGLES, 0, 3 * (ntri / 8)); glColor4f(1, 1, 1, 1);
        SwapBuffers(dc);
        frames++;
        now = GetTickCount();
        if (now - tlast >= 10000) {
            sprintf(line, "t=%lu frames=%d fps=%.1f glError=%04x\r\n", (now - t0) / 1000, frames, (frames - flast) * 1000.0 / (now - tlast), glGetError());
            logline(line); tlast = now; flast = frames;
        }
        if (now - t0 >= (DWORD)secs * 1000) break;
    }
done:
    sprintf(line, "done: %d frames in %lu s\r\n", frames, (GetTickCount() - t0) / 1000); logline(line);
    wglMakeCurrent(NULL, NULL); wglDeleteContext(rc); ReleaseDC(h, dc); DestroyWindow(h);
    CloseHandle(g_log);
    return 0;
}
