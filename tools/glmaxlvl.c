/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* glmaxlvl.c - GLMAXLVL.EXE <log>: which GL_TEXTURE_MAX_LEVEL uses push the driver into software drawing, and do the
 * replacements draw the same? Each mip level has its own colour (level 0 red, 1 green, 2 blue, 3 yellow, 4 magenta,
 * deeper white), so the pixel read back shows the level used. Times: glClear and a full-window quad, with glFinish. */
#include <windows.h>
#include <GL/gl.h>
#include <string.h>
static HANDLE g_log; static LARGE_INTEGER g_f;
static void out(const char *s) { DWORD w; WriteFile(g_log, s, lstrlenA(s), &w, NULL); FlushFileBuffers(g_log); }
static DWORD us(LARGE_INTEGER a) { LARGE_INTEGER b; QueryPerformanceCounter(&b); return (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / g_f.QuadPart); }
static const unsigned char COL[6][4] = { {255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,0,255},{255,0,255,255},{255,255,255,255} };
static unsigned char buf[256 * 256 * 4];
static void lvl(int l) { int s = 256 >> l, i; for (i = 0; i < s * s; i++) memcpy(buf + i * 4, COL[l > 5 ? 5 : l], 4); glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA, s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf); }
static DWORD quad(float rep) { LARGE_INTEGER t; QueryPerformanceCounter(&t); glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(-1, -1); glTexCoord2f(rep, 0); glVertex2f(1, -1); glTexCoord2f(rep, rep); glVertex2f(1, 1); glTexCoord2f(0, rep); glVertex2f(-1, 1); glEnd(); glFinish(); return us(t); }
static void test(const char *n, int levels, int maxl, int maxlod, int minf)
{
    GLuint id; int i; unsigned char a[4], b[4]; DWORD tc, tq; LARGE_INTEGER t; char l[256];
    glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minf); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (maxl >= 0) glTexParameteri(GL_TEXTURE_2D, 0x813D, maxl);
    if (maxlod >= 0) glTexParameteri(GL_TEXTURE_2D, 0x813B, maxlod);
    for (i = 0; i < levels; i++) lvl(i);
    QueryPerformanceCounter(&t); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glFinish(); tc = us(t);
    tq = quad(2.0f);   glReadPixels(200, 100, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, a);   /* about level 0-1 */
    quad(60.0f);       glReadPixels(200, 100, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, b);   /* far beyond level 4 */
    wsprintfA(l, "%-44s clear %7lu us quad %7lu us  near %02x%02x%02x far %02x%02x%02x err %04x\r\n", n, tc, tq, a[0], a[1], a[2], b[0], b[1], b[2], glGetError()); out(l);
    glBindTexture(GL_TEXTURE_2D, 0); glDeleteTextures(1, &id);
}
int main(int argc, char **argv)
{
    WNDCLASSA c; HWND w; HDC dc; HGLRC rc; PIXELFORMATDESCRIPTOR p; if (argc < 2) return 2;
    g_log = CreateFileA(argv[1], GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL); QueryPerformanceFrequency(&g_f);
    memset(&c, 0, sizeof(c)); c.lpfnWndProc = DefWindowProcA; c.hInstance = GetModuleHandleA(NULL); c.lpszClassName = "GLML"; c.style = CS_OWNDC; RegisterClassA(&c);
    w = CreateWindowExA(0, "GLML", "glmaxlvl", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 60, 60, 854, 480, NULL, NULL, c.hInstance, NULL); dc = GetDC(w);
    memset(&p, 0, sizeof(p)); p.nSize = sizeof(p); p.nVersion = 1; p.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; p.cColorBits = 32; p.cDepthBits = 24;
    SetPixelFormat(dc, ChoosePixelFormat(dc, &p), &p); rc = wglCreateContext(dc); wglMakeCurrent(dc, rc); out((const char *)glGetString(GL_RENDERER)); out("\r\n"); glEnable(GL_TEXTURE_2D);
    test("1 level, no MAX_LEVEL, NEAREST", 1, -1, -1, GL_NEAREST);
    test("1 level, MAX_LEVEL 0, NEAREST", 1, 0, -1, GL_NEAREST);
    test("1 level, MAX_LEVEL 0, NEAREST_MIPMAP_LINEAR", 1, 0, -1, GL_NEAREST_MIPMAP_LINEAR);
    test("5 levels, MAX_LEVEL 4, NEAREST_MIPMAP_LINEAR", 5, 4, -1, GL_NEAREST_MIPMAP_LINEAR);
    test("5 levels, MAX_LEVEL 4, NEAREST", 5, 4, -1, GL_NEAREST);
    test("9 levels, MAX_LEVEL 4, NEAREST_MIPMAP_LINEAR", 9, 4, -1, GL_NEAREST_MIPMAP_LINEAR);
    test("9 levels, MAX_LEVEL 8, NEAREST_MIPMAP_LINEAR", 9, 8, -1, GL_NEAREST_MIPMAP_LINEAR);
    test("9 levels, no MAX_LEVEL, NEAREST_MIPMAP_LINEAR", 9, -1, -1, GL_NEAREST_MIPMAP_LINEAR);
    test("9 levels, MAX_LOD 4, NEAREST_MIPMAP_LINEAR", 9, -1, 4, GL_NEAREST_MIPMAP_LINEAR);
    test("9 levels, MAX_LOD 0, NEAREST_MIPMAP_LINEAR", 9, -1, 0, GL_NEAREST_MIPMAP_LINEAR);
    out("done\r\n"); wglMakeCurrent(NULL, NULL); wglDeleteContext(rc); return 0;
}
