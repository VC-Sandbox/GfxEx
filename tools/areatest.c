/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* areatest <opengl layer dll> [out.txt] [seconds per size]: the drawing area of the OpenGL 3.2 part (GFXEX_GL32=1 GFXEX_AREA=1): a window with a frame gets pictures through
 * GfxExShowing / GfxExShow as from KernelEx-NG, changes its size; four corner marks have to be at the window's corners on the screen every time. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <GL/gl.h>
typedef PROC (WINAPI *GPA)(LPCSTR); static HMODULE m; static GPA gpa; static void *pr(const char *n) { void *p = gpa ? (void *)gpa(n) : 0; return p ? p : (void *)GetProcAddress(m, n); }
#define G(t, n) ((t)(void *)GetProcAddress(m, #n))
#define g(n) ((__typeof__(&n))pr(#n))
static void box(int x, int y, int w, int h, unsigned c) { g(glEnable)(GL_SCISSOR_TEST); g(glScissor)(x, y, w, h); g(glClearColor)((c & 255) / 255.f, (c >> 8 & 255) / 255.f, (c >> 16 & 255) / 255.f, 1); g(glClear)(GL_COLOR_BUFFER_BIT); g(glDisable)(GL_SCISSOR_TEST); }
static void pump(DWORD ms) { MSG q; DWORD t = GetTickCount(); do { while (PeekMessageA(&q, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&q); Sleep(5); } while (GetTickCount() - t < ms); }
int main(int c, char **v)
{
    static const int S[][2] = { { 640, 480 }, { 900, 700 }, { 500, 300 }, { 1000, 740 }, { 640, 480 } }; WNDCLASSA k = { 0 }; PIXELFORMATDESCRIPTOR d = { sizeof d, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, 0, 32 };
    int at[] = { 0x2091, 3, 0x2092, 2, 0x9126, 2, 0 }, i, j, bad = 0, all = 0; HWND w; HDC dc, sc; HGLRC r0, rc; HGLRC (WINAPI *ca)(HDC, HGLRC, const int *); void (WINAPI *sg)(HDC); BOOL (WINAPI *sh)(HDC); FILE *o = fopen(c > 2 ? v[2] : "areatest.txt", "w");
    m = LoadLibraryA(c > 1 ? v[1] : "gfxogl.dll"); if (!o || !m) return 2; k.style = CS_OWNDC; k.lpfnWndProc = DefWindowProcA; k.lpszClassName = "AREATEST"; k.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); RegisterClassA(&k);
    w = CreateWindowExA(WS_EX_TOPMOST, "AREATEST", "area", WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN, 20, 10, 700, 540, 0, 0, 0, 0); dc = GetDC(w); d.cAlphaBits = 8; pump(300);
    G(BOOL (WINAPI *)(HDC, int, const PIXELFORMATDESCRIPTOR *), wglSetPixelFormat)(dc, G(int (WINAPI *)(HDC, const PIXELFORMATDESCRIPTOR *), wglChoosePixelFormat)(dc, &d), &d);
    r0 = G(HGLRC (WINAPI *)(HDC), wglCreateContext)(dc); G(BOOL (WINAPI *)(HDC, HGLRC), wglMakeCurrent)(dc, r0); gpa = G(GPA, wglGetProcAddress); ca = (void *)gpa("wglCreateContextAttribsARB"); rc = ca ? ca(dc, 0, at) : 0; if (!rc) { fprintf(o, "FAIL no OpenGL 3.2\n"); return 3; }
    { HWND h = CreateWindowExA(0, "AREATEST", "", WS_POPUP, 0, 0, 64, 64, 0, 0, 0, 0); HDC hd = GetDC(h); int pf = GetPixelFormat(dc); SetPixelFormat(hd, pf, &d); ((BOOL (WINAPI *)(HDC, HGLRC))pr("wglMakeCurrent"))(hd, rc); }     /* as ANGLE: a hidden window first */
    sg = G(void (WINAPI *)(HDC), GfxExShowing); sh = G(BOOL (WINAPI *)(HDC), GfxExShow); if (!sg || !sh) { fprintf(o, "FAIL no GfxExShow\n"); return 4; }
    for (i = 0; i < 5; i++) { RECT q; POINT p = { 0, 0 }; BOOL s = FALSE; int W, H, f; SetWindowPos(w, 0, 0, 0, S[i][0], S[i][1], SWP_NOMOVE | SWP_NOZORDER); pump(100); GetClientRect(w, &q); W = q.right; H = q.bottom;
        for (f = 0; f < 3; f++) { if (!((BOOL (WINAPI *)(HDC, HGLRC))pr("wglMakeCurrent"))(dc, rc)) fprintf(o, "wglMakeCurrent failed %lu\n", GetLastError()); g(glViewport)(0, 0, W, H); box(0, 0, W, H, 0x404040); box(0, 0, 20, 20, 0x0000FF); box(W - 20, 0, 20, 20, 0x00FF00); box(0, H - 20, 20, 20, 0xFF0000); box(W - 20, H - 20, 20, 20, 0x00FFFF); { void *(WINAPI *fs)(GLenum, unsigned) = pr("glFenceSync"); if (fs) fs(0x9117, 0); } sg(dc); s = sh(dc); if (!s) SwapBuffers(dc); pump(60); }
        ClientToScreen(w, &p); sc = GetDC(0); { struct { int x, y; unsigned c; const char *n; } T[] = { { 5, H - 6, 0x0000FF, "lower left" }, { W - 6, H - 6, 0x00FF00, "lower right" }, { 5, 5, 0xFF0000, "upper left" }, { W - 6, 5, 0x00FFFF, "upper right" }, { W / 2, H / 2, 0x404040, "middle" } };
            for (j = 0; j < 5; j++) { unsigned x = GetPixel(sc, p.x + T[j].x, p.y + T[j].y); int ok = x == T[j].c; all++; bad += !ok; fprintf(o, "%s %dx%d %s: %06x, expected %06x\n", ok ? "PASS" : "FAIL", W, H, T[j].n, x, T[j].c); } } ReleaseDC(0, sc); all++; if (!s) { bad++; fprintf(o, "FAIL not shown by the layer\n"); }
        { HWND u; POINT z = { p.x + W / 2, p.y + H / 2 }; u = WindowFromPoint(z); all++; if (u != w) { bad++; fprintf(o, "FAIL the mouse meets another window\n"); } } pump(c > 3 ? atoi(v[3]) * 1000 : 0); }
    fprintf(o, "done, %d of %d failed\n", bad, all); fclose(o); return bad != 0;
}
