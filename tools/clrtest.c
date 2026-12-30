/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* clrtest <opengl layer dll> [out.txt]: OpenGL 3.2 as Chromium uses it: a texture that is drawn into begins with a clear that leaves its colours
 * (the stencil alone, some colours masked). What was in the texture must stay, a new one must be empty, never a piece of the window. */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
typedef PROC (WINAPI *GPA)(LPCSTR); typedef void (WINAPI *F2)(int, unsigned *); typedef void (WINAPI *F1)(GLenum, unsigned); typedef void (WINAPI *FT)(GLenum, GLenum, GLenum, unsigned, int);
static HMODULE m; static FILE *o; static int bad, all; static F1 bindf; static FT ftex; static F2 genf;
#define G(t, n) ((t)(void *)GetProcAddress(m, #n))
static GPA gpa; static void *pr(const char *n) { void *p = gpa ? (void *)gpa(n) : 0; return p ? p : (void *)GetProcAddress(m, n); }
#define g(n) ((__typeof__(&n))pr(#n))
static void cc(unsigned c) { g(glClearColor)((c & 255) / 255.f, (c >> 8 & 255) / 255.f, (c >> 16 & 255) / 255.f, (c >> 24) / 255.f); }
static void ck(const char *n, unsigned f, int x, int y, unsigned e) { unsigned p = 0x55; int ok; bindf(0x8D40, 0); bindf(0x8D40, f); g(glReadPixels)(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &p); g(glReadPixels)(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &p); ok = p == e; all++; bad += !ok; fprintf(o, "%s %s: %08x, expected %08x\n", ok ? "PASS" : "FAIL", n, p, e); bindf(0x8D40, 0); }
static void window(void) { bindf(0x8D40, 0); g(glDisable)(GL_SCISSOR_TEST); cc(0xFF2080FF); g(glClear)(GL_COLOR_BUFFER_BIT); }
static unsigned mk(unsigned *f) { unsigned t; g(glGenTextures)(1, &t); g(glBindTexture)(GL_TEXTURE_2D, t); g(glTexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); g(glTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, 100, 80, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL); genf(1, f); bindf(0x8D40, *f); ftex(0x8D40, 0x8CE0, GL_TEXTURE_2D, t, 0); return t; }
int main(int c, char **v)
{
    PIXELFORMATDESCRIPTOR d = { sizeof d, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, 0, 32 }; int at[] = { 0x2091, 3, 0x2092, 2, 0x9126, 2, 0 }; HWND w; HDC dc; HGLRC r0, rc; unsigned f; MSG q; HGLRC (WINAPI *ca)(HDC, HGLRC, const int *);
    o = fopen(c > 2 ? v[2] : "clrtest.txt", "w"); m = LoadLibraryA(c > 1 ? v[1] : "gfxogl.dll"); if (!o || !m) return 2;
    d.cAlphaBits = 8; d.cDepthBits = 24; d.cStencilBits = 8; w = CreateWindowA("STATIC", "clrtest", WS_POPUP | WS_VISIBLE, 60, 60, 320, 240, 0, 0, 0, 0); dc = GetDC(w); while (PeekMessageA(&q, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&q);
    G(BOOL (WINAPI *)(HDC, int, const PIXELFORMATDESCRIPTOR *), wglSetPixelFormat)(dc, G(int (WINAPI *)(HDC, const PIXELFORMATDESCRIPTOR *), wglChoosePixelFormat)(dc, &d), &d);
    r0 = G(HGLRC (WINAPI *)(HDC), wglCreateContext)(dc); G(BOOL (WINAPI *)(HDC, HGLRC), wglMakeCurrent)(dc, r0); gpa = G(GPA, wglGetProcAddress); ca = (void *)gpa("wglCreateContextAttribsARB"); rc = ca ? ca(dc, 0, at) : 0;
    if (!rc) { fprintf(o, "FAIL no OpenGL 3.2\ndone, 1 of 1 failed\n"); return 3; }
    G(BOOL (WINAPI *)(HDC, HGLRC), wglMakeCurrent)(dc, rc); fprintf(o, "%s\n", g(glGetString)(GL_VERSION)); genf = (F2)gpa("glGenFramebuffers"); bindf = (F1)gpa("glBindFramebuffer"); ftex = (FT)gpa("glFramebufferTexture2D"); g(glDisable)(GL_DITHER);
    window(); mk(&f); g(glClear)(GL_STENCIL_BUFFER_BIT); ck("new, stencil cleared", f, 20, 20, 0);
    window(); mk(&f); g(glEnable)(GL_SCISSOR_TEST); g(glScissor)(0, 0, 10, 10); cc(0xFF112233); g(glClear)(GL_COLOR_BUFFER_BIT); g(glDisable)(GL_SCISSOR_TEST); ck("new, a corner cleared: the rest", f, 50, 50, 0); ck("new, a corner cleared: the corner", f, 5, 5, 0xFF112233);
    window(); mk(&f); cc(0xFF112233); g(glClear)(GL_COLOR_BUFFER_BIT); ck("cleared", f, 20, 20, 0xFF112233); window(); bindf(0x8D40, f); g(glClear)(GL_STENCIL_BUFFER_BIT); ck("old, stencil cleared", f, 20, 20, 0xFF112233);
    window(); bindf(0x8D40, f); g(glClear)(GL_DEPTH_BUFFER_BIT); ck("old, depth cleared", f, 20, 20, 0xFF112233);
    window(); bindf(0x8D40, f); g(glColorMask)(1, 0, 0, 0); cc(0); g(glClear)(GL_COLOR_BUFFER_BIT); g(glColorMask)(1, 1, 1, 1); ck("old, one colour cleared", f, 20, 20, 0xFF112200);
    fprintf(o, "done, %d of %d failed\n", bad, all); fclose(o); return bad != 0;
}
