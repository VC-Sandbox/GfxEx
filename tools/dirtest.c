/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * dirtest <opengl layer dll> [out.txt] - the direct way of ogl_fbo.c (GFXEX_FBO=3 in the environment): a framebuffer as large as the window, its
 * texture drawn over the window, as Minecraft 1.13 / 1.14 does it; and everything that must not go that way. Each check reads pixels.
 */
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#define W 200
#define H 120
typedef PROC (WINAPI *GPA)(LPCSTR); typedef void (WINAPI *F2)(int, unsigned *); typedef void (WINAPI *F1)(GLenum, unsigned); typedef void (WINAPI *FT)(GLenum, GLenum, GLenum, unsigned, int);
static HMODULE m; static FILE *o; static int bad, all; static HDC dc; static F2 genf, delf; static F1 bindf; static FT ftex;
#define G(t, n) ((t)GetProcAddress(m, #n))
#define g(n) ((__typeof__(&n))GetProcAddress(m, #n))
static unsigned px(int x, int y) { unsigned v = 0; g(glReadPixels)(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &v); g(glReadPixels)(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &v); return v & 0xFFFFFF; }
static void ck(const char *n, int x, int y, unsigned want) { unsigned v = px(x, y); int k = v == want; all++; if (!k) bad++; fprintf(o, "%s %-52s (%3d,%3d) %06x want %06x\n", k ? "PASS" : "FAIL", n, x, y, v, want); fflush(o); }
static void col(unsigned c) { g(glColor4f)((c & 255) / 255.f, (c >> 8 & 255) / 255.f, (c >> 16 & 255) / 255.f, 1); }
static void cc(unsigned c) { g(glClearColor)((c & 255) / 255.f, (c >> 8 & 255) / 255.f, (c >> 16 & 255) / 255.f, 1); }
static void cam(void) { g(glViewport)(0, 0, W, H); g(glMatrixMode)(GL_PROJECTION); g(glLoadIdentity)(); g(glOrtho)(0, W, H, 0, 1000, 3000); g(glMatrixMode)(GL_MODELVIEW); g(glLoadIdentity)(); g(glTranslatef)(0, 0, -2000); }
/* y from the top, as the game counts; x, y, w, h in pixels */
static void rect(int x, int y, int w, int h, unsigned c) { float v[12] = { x, y + h, 0, x + w, y + h, 0, x + w, y, 0, x, y, 0 }; g(glDisable)(GL_TEXTURE_2D); col(c); g(glEnableClientState)(GL_VERTEX_ARRAY); g(glVertexPointer)(3, GL_FLOAT, 0, v); g(glDrawArrays)(GL_QUADS, 0, 4); g(glDisableClientState)(GL_VERTEX_ARRAY); }
/* the texture over w x h of the window, as Minecraft's Framebuffer.draw */
static void show(unsigned t, int w, int h, unsigned c)
{
    struct { float x, y, z, u, v; unsigned c; } v[4] = { { 0, h, 0, 0, 0, c }, { w, h, 0, 1, 0, c }, { w, 0, 0, 1, 1, c }, { 0, 0, 0, 0, 1, c } };
    g(glColorMask)(1, 1, 1, 0); g(glDisable)(GL_DEPTH_TEST); g(glDepthMask)(0); cam(); g(glEnable)(GL_TEXTURE_2D); g(glBindTexture)(GL_TEXTURE_2D, t); g(glColor4f)(1, 1, 1, 1);
    g(glEnableClientState)(GL_VERTEX_ARRAY); g(glEnableClientState)(GL_TEXTURE_COORD_ARRAY); g(glEnableClientState)(GL_COLOR_ARRAY); g(glVertexPointer)(3, GL_FLOAT, sizeof v[0], &v[0].x); g(glTexCoordPointer)(2, GL_FLOAT, sizeof v[0], &v[0].u); g(glColorPointer)(4, GL_UNSIGNED_BYTE, sizeof v[0], &v[0].c);
    g(glDrawArrays)(GL_QUADS, 0, 4); g(glDisableClientState)(GL_VERTEX_ARRAY); g(glDisableClientState)(GL_TEXTURE_COORD_ARRAY); g(glDisableClientState)(GL_COLOR_ARRAY); g(glBindTexture)(GL_TEXTURE_2D, 0); g(glDepthMask)(1); g(glColorMask)(1, 1, 1, 1);
}
static unsigned mk(int w, int h, unsigned *f) { unsigned t; g(glGenTextures)(1, &t); g(glBindTexture)(GL_TEXTURE_2D, t); g(glTexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); g(glTexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); g(glTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL); genf(1, f); bindf(0x8D40, *f); ftex(0x8D40, 0x8CE0, GL_TEXTURE_2D, t, 0); bindf(0x8D40, 0); g(glBindTexture)(GL_TEXTURE_2D, 0); return t; }
static void fclear(unsigned f, unsigned c) { bindf(0x8D40, f); cam(); cc(c); g(glClear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); }
static void wclear(unsigned c) { cc(c); g(glClear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); }
static unsigned sh[W * H];
int main(int c, char **v)
{
    PIXELFORMATDESCRIPTOR d = { sizeof d, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, 0, 32 }; HWND w; HGLRC rc; unsigned f, t, f2, t2; int i; MSG q; GPA gpa;
    o = fopen(c > 2 ? v[2] : "dirtest.txt", "w"); m = LoadLibraryA(c > 1 ? v[1] : "gfxogl.dll"); if (!o || !m) return 2;
    d.cDepthBits = 24; w = CreateWindowA("STATIC", "dirtest", WS_POPUP | WS_VISIBLE, 60, 60, W, H, 0, 0, 0, 0); dc = GetDC(w); while (PeekMessageA(&q, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&q);
    G(BOOL (WINAPI *)(HDC, int, const PIXELFORMATDESCRIPTOR *), wglSetPixelFormat)(dc, G(int (WINAPI *)(HDC, const PIXELFORMATDESCRIPTOR *), wglChoosePixelFormat)(dc, &d), &d);
    rc = G(HGLRC (WINAPI *)(HDC), wglCreateContext)(dc); G(BOOL (WINAPI *)(HDC, HGLRC), wglMakeCurrent)(dc, rc); g(glGetString)(GL_EXTENSIONS); gpa = G(GPA, wglGetProcAddress);
    genf = (F2)gpa("glGenFramebuffers"); delf = (F2)gpa("glDeleteFramebuffers"); bindf = (F1)gpa("glBindFramebuffer"); ftex = (FT)gpa("glFramebufferTexture2D"); if (!genf || !bindf || !ftex) { fprintf(o, "no framebuffer objects\n"); return 3; }
    g(glDisable)(GL_DITHER); t = mk(W, H, &f);
#define SWAP() G(BOOL (WINAPI *)(HDC), wglSwapBuffers)(dc)
    for (i = 0; i < 12; i++) {                                  /* frames as the game makes them: plain ones first */
        unsigned a = i < 6 ? 0x3030EF : 0x203040 + i * 0x101010; wclear(0x00FF00); fclear(f, a); rect(20, 10, 50, 40, 0xFF0000 + i); bindf(0x8D40, 0); wclear(0x00FF00); show(t, W, H, 0xFFFFFFFF);
        ck("frame: background", 5, 5, a); ck("frame: rectangle", 30, H - 1 - 20, 0xFF0000 + i); SWAP();
    }
    bindf(0x8D40, f); cam(); rect(100, 60, 20, 20, 0x00FFFF); ck("no clear: older picture still there", 30, H - 1 - 20, 0xFF000B); ck("no clear: new rectangle", 105, H - 1 - 65, 0x00FFFF); bindf(0x8D40, 0); wclear(0); show(t, W, H, 0xFFFFFFFF); ck("no clear: shown", 105, H - 1 - 65, 0x00FFFF);
    cam(); rect(0, 0, 30, 30, 0xFFFFFF); ck("drawn over the shown picture", 10, H - 1 - 10, 0xFFFFFF); SWAP();
    bindf(0x8D40, f); ck("the framebuffer did not get that", 10, H - 1 - 10, 0xD0E0F0); ck("and kept its own", 105, H - 1 - 65, 0x00FFFF);
    g(glBindTexture)(GL_TEXTURE_2D, t); cam(); rect(150, 5, 10, 10, 0x0000FF); g(glBindTexture)(GL_TEXTURE_2D, t); bindf(0x8D40, 0); g(glGetTexImage)(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, sh); all++; i = (sh[(H - 1 - 8) * W + 155] & 0xFFFFFF) == 0x0000FF && (sh[(H - 1 - 65) * W + 105] & 0xFFFFFF) == 0x00FFFF; if (!i) bad++; fprintf(o, "%s screenshot through glGetTexImage %06x %06x\n", i ? "PASS" : "FAIL", sh[(H - 1 - 8) * W + 155], sh[(H - 1 - 65) * W + 105]);
    g(glBindTexture)(GL_TEXTURE_2D, 0);
    for (i = 0; i < 2; i++) { fclear(f, 0x112233); bindf(0x8D40, 0); wclear(0x445566); show(t, W, H, 0xFFFFFFFF); SWAP(); }
    fclear(f, 0x112233); rect(0, H - 10, 10, 10, 0xEEDDCC); bindf(0x8D40, 0); wclear(0x445566); show(t, W / 2, H, 0xFFFFFFFF); ck("half the window: picture", 20, 20, 0x112233); ck("half the window: cleared part", W - 20, 20, 0x445566); SWAP();
    fclear(f, 0x112233); bindf(0x8D40, 0); wclear(0x445566); ck("read after the window's clear", 50, 50, 0x445566); show(t, W, H, 0xFFFFFFFF); ck("then shown", 50, 50, 0x112233); SWAP();
    fclear(f, 0x808080); bindf(0x8D40, 0); wclear(0x000000); g(glEnable)(GL_BLEND); g(glBlendFunc)(GL_ONE, GL_ONE); show(t, W, H, 0xFFFFFFFF); g(glDisable)(GL_BLEND); ck("added to black", 50, 50, 0x808080); wclear(0x202020); g(glEnable)(GL_BLEND); show(t, W, H, 0xFFFFFFFF); g(glDisable)(GL_BLEND); ck("added to grey", 50, 50, 0xA0A0A0); SWAP();
    fclear(f, 0xFFFFFF); bindf(0x8D40, 0); wclear(0); show(t, W, H, 0xFF0000FF); ck("tinted", 50, 50, 0x0000FF); SWAP();
    t2 = mk(W, H, &f2); fclear(f, 0x337755); rect(0, 0, 20, 20, 0x010203); fclear(f2, 0x909090); show(t, W / 2, H, 0xFFFFFFFF); ck("second framebuffer: first one's picture", 40, 40, 0x337755); ck("second framebuffer: its own", W - 5, 40, 0x909090); bindf(0x8D40, 0); wclear(0); show(t2, W, H, 0xFFFFFFFF); ck("second framebuffer shown", W - 5, 40, 0x909090); SWAP();
    bindf(0x8D40, f); ck("the first one again", 10, H - 1 - 10, 0x010203); ck("the first one again, background", 60, 60, 0x337755);
    {   /* a small piece out of a larger picture, bytes in the order R G B A, as the game sends its animated textures */
        static unsigned big[64 * 40]; unsigned ts; int x, y; for (y = 0; y < 40; y++) for (x = 0; x < 64; x++) big[y * 64 + x] = 0xFF000000 | 0x20 << 16 | (y * 6) << 8 | x * 4;
        g(glGenTextures)(1, &ts); g(glBindTexture)(GL_TEXTURE_2D, ts); g(glTexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); g(glTexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); g(glTexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, W < 256 ? 256 : W, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        g(glPixelStorei)(0x0CF2, 64); g(glPixelStorei)(0x0CF3, 8); g(glPixelStorei)(0x0CF4, 32); g(glPixelStorei)(0x0CF5, 4); g(glTexSubImage2D)(GL_TEXTURE_2D, 0, 16, 32, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, big);
        { int k[3]; g(glGetIntegerv)(0x0CF2, &k[0]); g(glGetIntegerv)(0x0CF3, &k[1]); g(glGetIntegerv)(0x0CF4, &k[2]); all++; i = k[0] == 64 && k[1] == 8 && k[2] == 32; if (!i) bad++; fprintf(o, "%s unpack settings kept %d %d %d\n", i ? "PASS" : "FAIL", k[0], k[1], k[2]); }
        g(glPixelStorei)(0x0CF2, 0); g(glPixelStorei)(0x0CF3, 0); g(glPixelStorei)(0x0CF4, 0);
        bindf(0x8D40, 0); wclear(0); g(glViewport)(0, 0, W, H); g(glMatrixMode)(GL_PROJECTION); g(glLoadIdentity)(); g(glMatrixMode)(GL_MODELVIEW); g(glLoadIdentity)(); g(glEnable)(GL_TEXTURE_2D); g(glColor4f)(1, 1, 1, 1); g(glTexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        g(glBegin)(GL_QUADS); g(glTexCoord2f)(16 / 256.f, 32 / 128.f); g(glVertex2f)(-1, -1); g(glTexCoord2f)(32 / 256.f, 32 / 128.f); g(glVertex2f)(-1 + 2 * 160.f / W, -1); g(glTexCoord2f)(32 / 256.f, 48 / 128.f); g(glVertex2f)(-1 + 2 * 160.f / W, -1 + 2 * 112.f / H); g(glTexCoord2f)(16 / 256.f, 48 / 128.f); g(glVertex2f)(-1, -1 + 2 * 112.f / H); g(glEnd)();
        ck("small piece, first pixel", 5, 3, 0x20 << 16 | (8 * 6) << 8 | 32 * 4); ck("small piece, last pixel", 155, 108, 0x20 << 16 | (23 * 6) << 8 | 47 * 4); ck("small piece, column 3 row 9", 35, 66, 0x20 << 16 | (17 * 6) << 8 | 35 * 4); g(glBindTexture)(GL_TEXTURE_2D, 0); g(glDeleteTextures)(1, &ts);
    }
    bindf(0x8D40, 0); wclear(0x998877); g(glDeleteTextures)(1, &t); delf(1, &f); ck("texture deleted, window cleared", 50, 50, 0x998877); SWAP();
    fprintf(o, "done, %d of %d failed\n", bad, all); fclose(o); G(BOOL (WINAPI *)(HDC, HGLRC), wglMakeCurrent)(0, 0); G(BOOL (WINAPI *)(HGLRC), wglDeleteContext)(rc); ReleaseDC(w, dc); DestroyWindow(w); return bad != 0;
}
