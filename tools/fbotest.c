/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * fbotest <opengl layer dll> [out.txt] - framebuffer objects and non-power-of-two textures through the layer (ogl_fbo.c), as
 * games use them: draw into a texture, show it, go back and forth, read every result back. Run with GFXEX_FBO=1, or 2 on
 * a driver that has framebuffer objects itself. Needs no import of opengl32.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 300
#define H 200
typedef unsigned int U; static HMODULE m; static FILE *o; static int fails, checks;
static PROC(WINAPI *gpa)(LPCSTR);
static void *G(const char *n) { void *p = (void *)GetProcAddress(m, n); if (!p) p = (void *)gpa(n); if (!p) { fprintf(o, "missing %s\n", n); fails++; } return p; }
#define F(ret, name, args) typedef ret (WINAPI *T_##name) args; static T_##name name;
F(void, glClear, (U)) F(void, glClearColor, (float, float, float, float)) F(void, glBegin, (U)) F(void, glEnd, (void)) F(void, glVertex2f, (float, float)) F(void, glTexCoord2f, (float, float)) F(void, glColor4f, (float, float, float, float))
F(void, glEnable, (U)) F(void, glDisable, (U)) F(void, glBindTexture, (U, U)) F(void, glGenTextures, (int, U *)) F(void, glTexImage2D, (U, int, int, int, int, int, U, U, const void *)) F(void, glTexParameteri, (U, U, int))
F(void, glViewport, (int, int, int, int)) F(void, glReadPixels, (int, int, int, int, U, U, void *)) F(U, glGetError, (void)) F(void, glMatrixMode, (U)) F(void, glLoadIdentity, (void)) F(void, glScalef, (float, float, float))
F(void, glGetFloatv, (U, float *)) F(void, glVertexPointer, (int, U, int, const void *)) F(void, glTexCoordPointer, (int, U, int, const void *)) F(void, glEnableClientState, (U)) F(void, glDrawArrays, (U, int, int)) F(const char *, glGetString, (U))
F(void, glGetTexImage, (U, int, U, U, void *)) F(void, glGetTexLevelParameteriv, (U, int, U, int *)) F(void, glPixelStorei, (U, int)) F(void, glScissor, (int, int, int, int)) F(void, glFinish, (void)) F(void, glTexSubImage2D, (U, int, int, int, int, int, U, U, const void *))
F(void, glCopyTexSubImage2D, (U, int, int, int, int, int, int, int)) F(void, glDeleteTextures, (int, const U *)) F(void, glDeleteFramebuffersEXT, (int, const U *)) F(void, glGenFramebuffersEXT, (int, U *)) F(void, glBindFramebufferEXT, (U, U)) F(void, glFramebufferTexture2DEXT, (U, U, U, U, int)) F(U, glCheckFramebufferStatusEXT, (U)) F(void, glGenerateMipmapEXT, (U)) F(void, glGenRenderbuffersEXT, (int, U *)) F(void, glBindRenderbufferEXT, (U, U)) F(void, glRenderbufferStorageEXT, (U, U, int, int)) F(void, glFramebufferRenderbufferEXT, (U, U, U, U))
static void quad(float x0, float y0, float x1, float y1) { glBegin(7); glTexCoord2f(0, 0); glVertex2f(x0, y0); glTexCoord2f(1, 0); glVertex2f(x1, y0); glTexCoord2f(1, 1); glVertex2f(x1, y1); glTexCoord2f(0, 1); glVertex2f(x0, y1); glEnd(); }
static void rect(float x0, float y0, float x1, float y1, float r, float g, float b) { glDisable(0x0DE1); glColor4f(r, g, b, 1); quad(x0, y0, x1, y1); glColor4f(1, 1, 1, 1); }
static void show(U t, float x0, float y0, float x1, float y1) { glEnable(0x0DE1); glBindTexture(0x0DE1, t); quad(x0, y0, x1, y1); glDisable(0x0DE1); }
static void want(const char *what, int x, int y, U rgb)
{
    BYTE p[4] = { 0 }; int i, ok = 1; glFinish(); glReadPixels(x, y, 1, 1, 0x1908, 0x1401, p); glReadPixels(x, y, 1, 1, 0x1908, 0x1401, p);      /* ATI's Windows 98 driver: the first read after drawing can give the picture before */ checks++;
    for (i = 0; i < 3; i++) if (abs(p[i] - (int)(rgb >> (16 - 8 * i) & 255)) > 12) ok = 0;
    if (!ok) fails++;
    fprintf(o, "%s %-46s (%3d,%3d) %02x%02x%02x want %06x\n", ok ? "PASS" : "FAIL", what, x, y, p[0], p[1], p[2], rgb);
}
static U fbo(int w, int h, U *tex)
{
    U f, rb, st; glGenTextures(1, tex); glBindTexture(0x0DE1, *tex); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600); glTexParameteri(0x0DE1, 0x2802, 0x2900); glTexParameteri(0x0DE1, 0x2803, 0x2900);
    glTexImage2D(0x0DE1, 0, 0x8058, w, h, 0, 0x1908, 0x1401, NULL); glGenFramebuffersEXT(1, &f); glBindFramebufferEXT(0x8D40, f); glFramebufferTexture2DEXT(0x8D40, 0x8CE0, 0x0DE1, *tex, 0);
    glGenRenderbuffersEXT(1, &rb); glBindRenderbufferEXT(0x8D41, rb); glRenderbufferStorageEXT(0x8D41, 0x81A6, w, h); glFramebufferRenderbufferEXT(0x8D40, 0x8D00, 0x8D41, rb);
    st = glCheckFramebufferStatusEXT(0x8D40); fprintf(o, "framebuffer %u %dx%d status %04x\n", f, w, h, st); if (st != 0x8CD5) fails++; glBindFramebufferEXT(0x8D40, 0); return f;
}
int main(int c, char **v)
{
    PIXELFORMATDESCRIPTOR d; HWND w; HDC dc; HGLRC rc; RECT r = { 0, 0, W, H }; U t1, t2, f1, f2, t3, t4; int i, x, y, frame; static BYTE px[101 * 67 * 4], mip[64 * 64 * 4]; float mt[16];
    HGLRC(WINAPI *cc)(HDC); BOOL(WINAPI *mc)(HDC, HGLRC); int(WINAPI *cp)(HDC, const PIXELFORMATDESCRIPTOR *); BOOL(WINAPI *sp)(HDC, int, const PIXELFORMATDESCRIPTOR *);
    o = fopen(c > 2 ? v[2] : "fbotest.txt", "w"); m = LoadLibraryA(c > 1 ? v[1] : "gfxogl.dll"); if (!o || !m) return 2;
    gpa = (void *)GetProcAddress(m, "wglGetProcAddress"); cc = (void *)GetProcAddress(m, "wglCreateContext"); mc = (void *)GetProcAddress(m, "wglMakeCurrent"); cp = (void *)GetProcAddress(m, "wglChoosePixelFormat"); sp = (void *)GetProcAddress(m, "wglSetPixelFormat");
    AdjustWindowRect(&r, WS_POPUP, FALSE); w = CreateWindowA("STATIC", "fbotest", WS_POPUP | WS_VISIBLE, 60, 60, W, H, 0, 0, 0, 0); dc = GetDC(w); memset(&d, 0, sizeof d); d.nSize = sizeof d; d.nVersion = 1; d.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; d.cColorBits = 32; d.cAlphaBits = 8; d.cDepthBits = 24;
    sp(dc, cp(dc, &d), &d); rc = cc(dc); if (!rc || !mc(dc, rc)) { fprintf(o, "no context\n"); return 3; }
#define L(n) n = (T_##n)G(#n);
    L(glClear) L(glClearColor) L(glBegin) L(glEnd) L(glVertex2f) L(glTexCoord2f) L(glColor4f) L(glEnable) L(glDisable) L(glBindTexture) L(glGenTextures) L(glTexImage2D) L(glTexParameteri) L(glViewport) L(glReadPixels) L(glGetError) L(glMatrixMode) L(glLoadIdentity) L(glScalef) L(glGetFloatv) L(glVertexPointer) L(glTexCoordPointer) L(glEnableClientState) L(glDrawArrays) L(glGetString) L(glGetTexImage) L(glGetTexLevelParameteriv) L(glPixelStorei) L(glScissor) L(glFinish) L(glTexSubImage2D)
    fprintf(o, "%s, %s; EXT_framebuffer_object %s\n", glGetString(0x1F01), glGetString(0x1F02), strstr(glGetString(0x1F03), "GL_EXT_framebuffer_object") ? "listed" : "NOT listed");
    L(glCopyTexSubImage2D) L(glDeleteTextures) L(glDeleteFramebuffersEXT)
    L(glGenFramebuffersEXT) L(glBindFramebufferEXT) L(glFramebufferTexture2DEXT) L(glCheckFramebufferStatusEXT) L(glGenerateMipmapEXT) L(glGenRenderbuffersEXT) L(glBindRenderbufferEXT) L(glRenderbufferStorageEXT) L(glFramebufferRenderbufferEXT)
    if (fails) { fprintf(o, "done, %d failed\n", fails); return fails; }
    glViewport(0, 0, W, H); f1 = fbo(W, H, &t1); f2 = fbo(64, 48, &t2);
    for (frame = 0; frame < 3; frame++) {
        fprintf(o, "frame %d\n", frame);
        /* 1. the whole scene into a window-sized texture, then shown (Minecraft 1.13 / 1.14) */
        glBindFramebufferEXT(0x8D40, f1); glViewport(0, 0, W, H); glClearColor(0, 0, 1, 0); glClear(0x4100); rect(-1, -1, 0, 1, 1, 0, 0);
        glBindFramebufferEXT(0x8D40, 0); glClearColor(0, 0, 0, 0); glClear(0x4100); want("window after its own clear", 10, 10, 0x000000);
        show(t1, -1, -1, 1, 1); want("scene texture, left half", 20, 100, 0xFF0000); want("scene texture, right half", W - 20, 100, 0x0000FF); want("scene texture, right edge", W - 1, H - 1, 0x0000FF); want("scene texture, middle left", W / 2 - 2, 50, 0xFF0000); want("scene texture, middle right", W / 2 + 1, 50, 0x0000FF);
        /* 2. a small texture in the middle of drawing the window: the window's picture must survive */
        rect(-1, -1, -0.5f, -0.5f, 0, 1, 0); glBindFramebufferEXT(0x8D40, f2); glViewport(0, 0, 64, 48); glClearColor(1, 1, 0, 1); glClear(0x4000); rect(0, 0, 1, 1, 1, 0, 1);
        glBindFramebufferEXT(0x8D40, 0); glViewport(0, 0, W, H); show(t2, 0, 0, 1, 1); want("window kept: green corner", 5, 5, 0x00FF00); want("window kept: red", 20, 150, 0xFF0000); want("window kept: blue", W - 20, 20, 0x0000FF); want("small texture: yellow part", W / 2 + 10, H / 2 + 10, 0xFFFF00); want("small texture: magenta part", W - 10, H - 10, 0xFF00FF);
        /* 3. back into the first one without clearing: its picture must still be there */
        glBindFramebufferEXT(0x8D40, f1); rect(0.5f, 0.5f, 1, 1, 1, 1, 1); glBindFramebufferEXT(0x8D40, 0); show(t1, -1, -1, 1, 1); want("scene kept: red", 20, 20, 0xFF0000); want("scene kept: blue", W - 20, 20, 0x0000FF); want("scene added: white", W - 10, H - 10, 0xFFFFFF);
        SwapBuffers(dc);
    }
    /* 4. non-power-of-two textures: coordinates through immediate mode and arrays, with a texture matrix of the program */
    for (y = 0; y < 67; y++) for (x = 0; x < 101; x++) { BYTE *q = px + 4 * (y * 101 + x); q[0] = x < 50 ? 255 : 0; q[1] = y < 33 ? 255 : 0; q[2] = 128; q[3] = 255; }
    glGenTextures(1, &t3); glBindTexture(0x0DE1, t3); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600); glTexImage2D(0x0DE1, 0, 0x8058, 101, 67, 0, 0x1908, 0x1401, px);
    glClearColor(0, 0, 0, 0); glClear(0x4000); show(t3, -1, -1, 1, 1); want("101x67: lower left", 10, 10, 0xFFFF80); want("101x67: lower right", W - 5, 10, 0x00FF80); want("101x67: upper left", 10, H - 5, 0xFF0080); want("101x67: upper right", W - 2, H - 2, 0x000080); want("101x67: just left of the middle", W * 49 / 101, 10, 0xFFFF80); want("101x67: just right of the middle", W * 51 / 101, 10, 0x00FF80);
    glMatrixMode(0x1702); glLoadIdentity(); glScalef(0.4f, 0.4f, 1); glMatrixMode(0x1700); glClear(0x4000); show(t3, -1, -1, 1, 1); want("101x67, own texture matrix: far corner", W - 5, H - 5, 0xFFFF80); glGetFloatv(0x0BA8, mt); checks++; if (mt[0] < 0.39f || mt[0] > 0.41f) { fails++; fprintf(o, "FAIL texture matrix not put back: %f\n", mt[0]); }
    glMatrixMode(0x1702); glLoadIdentity(); glMatrixMode(0x1700);
    {   static const float vtx[8] = { -1, -1, 1, -1, 1, 1, -1, 1 }, tc[8] = { 0, 0, 1, 0, 1, 1, 0, 1 }; glClear(0x4000); glEnable(0x0DE1); glEnableClientState(0x8074); glEnableClientState(0x8078); glVertexPointer(2, 0x1406, 0, vtx); glTexCoordPointer(2, 0x1406, 0, tc); glDrawArrays(7, 0, 4); glDisable(0x0DE1); want("101x67 by arrays: upper right", W - 2, H - 2, 0x000080); want("101x67 by arrays: lower left", 3, 3, 0xFFFF80); }
    /* 4b. read back: exactly w x h, nothing written behind it (Minecraft's picture of a new world) */
    {   int gw = 0, gh = 0, n = 101 * 67 * 4, bad = 0, k; BYTE *b = malloc(n + 4096); glBindTexture(0x0DE1, t3); glGetTexLevelParameteriv(0x0DE1, 0, 0x1000, &gw); glGetTexLevelParameteriv(0x0DE1, 0, 0x1001, &gh);
        memset(b, 0xA5, n + 4096); glGetTexImage(0x0DE1, 0, 0x1908, 0x1401, b); for (k = 0; k < 4096; k++) if (b[n + k] != 0xA5) bad = 1; checks += 3;
        if (gw != 101 || gh != 67) { fails++; fprintf(o, "FAIL size of 101x67 given as %dx%d\n", gw, gh); }
        if (bad) { fails++; fprintf(o, "FAIL read back of 101x67 writes behind its end\n"); }
        if (memcmp(b, px, n)) { fails++; fprintf(o, "FAIL read back of 101x67 differs\n"); }
        memset(b, 0xA5, n + 4096); glGetTexImage(0x0DE1, 0, 0x1907, 0x1401, b); checks++; if (b[304 * 66 + 100 * 3 + 2] != 128 || b[304 * 67] != 0xA5 || b[303] != 0xA5) { fails++; fprintf(o, "FAIL read back as RGB with rows of 304 bytes\n"); }
        free(b); }
    /* 5. mipmaps: black and white columns become grey when small */
    for (i = 0; i < 64 * 64; i++) { mip[4 * i] = mip[4 * i + 1] = mip[4 * i + 2] = (i & 1) ? 255 : 0; mip[4 * i + 3] = 255; }
    glGenTextures(1, &t4); glBindTexture(0x0DE1, t4); glTexParameteri(0x0DE1, 0x2801, 0x2700); glTexParameteri(0x0DE1, 0x2800, 0x2600); glTexImage2D(0x0DE1, 0, 0x8058, 64, 64, 0, 0x1908, 0x1401, mip); glGenerateMipmapEXT(0x0DE1); glClear(0x4000); show(t4, -1, -1, -0.9f, -0.85f); want("mipmap made: grey", 6, 6, 0x808080);
    /* 6. reading a framebuffer just bound, without drawing; the window's picture is back at once */
    glBindFramebufferEXT(0x8D40, f1); glClearColor(1, 0, 0, 1); glClear(0x4100); glBindFramebufferEXT(0x8D40, 0); glClearColor(0, 1, 0, 1); glClear(0x4100);
    glBindFramebufferEXT(0x8D40, f1); { BYTE q[4] = { 0 }; glReadPixels(20, 20, 1, 1, 0x1908, 0x1401, q); checks++; if (q[0] < 243 || q[1] > 12) { fails++; fprintf(o, "FAIL framebuffer read right after binding: %02x%02x%02x want ff0000\n", q[0], q[1], q[2]); } }
    glBindFramebufferEXT(0x8D40, 0); want("window back without drawing", 20, 20, 0x00FF00);
    /* 7. a texture that already has a picture becomes the framebuffer's: drawn on, not lost */
    glBindTexture(0x0DE1, t3); glBindFramebufferEXT(0x8D40, f2); glFramebufferTexture2DEXT(0x8D40, 0x8CE0, 0x0DE1, t3, 0); glViewport(0, 0, 101, 67); rect(-1, -1, 0, 0, 0, 0, 0); glBindFramebufferEXT(0x8D40, 0); glViewport(0, 0, W, H);
    glClearColor(0, 0, 0, 0); glClear(0x4000); show(t3, -1, -1, 1, 1); want("texture's own picture kept", W - 5, H - 5, 0x000080); want("texture's own picture, drawn on", 10, 10, 0x000000);
    /* 8. linear filtering at the padded edges: nothing dark mixed in, also after a partial update and after drawing into it */
    {   static BYTE wh[104 * 70 * 4]; U t5; int n = 104 * 70 * 4; memset(wh, 255, n); glGenTextures(1, &t5); glBindTexture(0x0DE1, t5); glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601); glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F);
        glTexImage2D(0x0DE1, 0, 0x8058, 101, 67, 0, 0x1908, 0x1401, wh); glClear(0x4000); show(t5, -1, -1, 1, 1); want("linear: right edge", W - 1, 100, 0xFFFFFF); want("linear: upper edge", 100, H - 1, 0xFFFFFF); want("linear: corner", W - 1, H - 1, 0xFFFFFF);
        for (i = 0; i < n; i += 4) wh[i] = 0; glBindTexture(0x0DE1, t5); glPixelStorei(0x0CF2, 104); glPixelStorei(0x0CF3, 2); glPixelStorei(0x0CF4, 3); glTexSubImage2D(0x0DE1, 0, 0, 0, 101, 67, 0x1908, 0x1401, wh); glPixelStorei(0x0CF2, 0); glPixelStorei(0x0CF3, 0); glPixelStorei(0x0CF4, 0);
        glClear(0x4000); show(t5, -1, -1, 1, 1); want("linear, updated: right edge", W - 1, 100, 0x00FFFF); want("linear, updated: upper edge", 100, H - 1, 0x00FFFF); want("linear, updated: corner", W - 1, H - 1, 0x00FFFF);
        glGenFramebuffersEXT(1, &f2); glBindFramebufferEXT(0x8D40, f2); glFramebufferTexture2DEXT(0x8D40, 0x8CE0, 0x0DE1, t5, 0); glClearColor(1, 1, 0, 1); glClear(0x4000); glBindFramebufferEXT(0x8D40, 0); glClearColor(0, 0, 0, 0); glClear(0x4000); show(t5, -1, -1, 1, 1); want("linear, drawn into: corner", W - 1, H - 1, 0xFFFF00); want("linear, drawn into: right edge", W - 1, 100, 0xFFFF00); }
    /* 8b. more ways into a texture: attached with its first (mipmap) filter, copied into, framebuffer deleted while bound */
    {   static BYTE rd[64 * 64 * 4]; U t6, t7, t8, f; for (i = 0; i < 64 * 64; i++) { rd[4 * i] = rd[4 * i + 3] = 255; } glGenTextures(1, &t6); glBindTexture(0x0DE1, t6); glTexImage2D(0x0DE1, 0, 0x8058, 64, 64, 0, 0x1908, 0x1401, rd);
        glGenFramebuffersEXT(1, &f); glBindFramebufferEXT(0x8D40, f); glFramebufferTexture2DEXT(0x8D40, 0x8CE0, 0x0DE1, t6, 0); glViewport(0, 0, 64, 64); rect(-1, -1, 0, 0, 0, 0, 1); want("mipmap filter: picture kept", 50, 50, 0xFF0000); want("mipmap filter: drawn on", 10, 10, 0x0000FF);
        glBindFramebufferEXT(0x8D40, 0); glViewport(0, 0, W, H); glClearColor(1, 1, 1, 1); glClear(0x4000); glGenTextures(1, &t7); glBindTexture(0x0DE1, t7); glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601); glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F);
        glTexImage2D(0x0DE1, 0, 0x8058, 101, 67, 0, 0x1908, 0x1401, NULL); glCopyTexSubImage2D(0x0DE1, 0, 0, 0, 0, 0, 101, 67); glClearColor(0, 0, 0, 0); glClear(0x4000); show(t7, -1, -1, 1, 1); want("copied into: right edge", W - 1, 100, 0xFFFFFF); want("copied into: corner", W - 1, H - 1, 0xFFFFFF);
        glGenTextures(1, &t8); glBindTexture(0x0DE1, t8); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600); glTexImage2D(0x0DE1, 0, 0x8058, 64, 64, 0, 0x1908, 0x1401, NULL);
        glGenFramebuffersEXT(1, &f); glBindFramebufferEXT(0x8D40, f); glFramebufferTexture2DEXT(0x8D40, 0x8CE0, 0x0DE1, t8, 0); glClearColor(0, 1, 0, 1); glClear(0x4000); glDeleteFramebuffersEXT(1, &f); glClearColor(0, 0, 0, 0); glClear(0x4000); show(t8, -1, -1, 1, 1); want("framebuffer deleted while bound", 100, 100, 0x00FF00);
        glGenFramebuffersEXT(1, &f); glBindFramebufferEXT(0x8D40, f); glFramebufferTexture2DEXT(0x8D40, 0x8CE0, 0x0DE1, t8, 0); glClear(0x4000); glDeleteTextures(1, &t8); glDeleteFramebuffersEXT(1, &f); }
    /* 9. the program's pixel store settings: skipped rows on reading, a row length while mipmaps are made */
    {   int n = 101 * 67 * 4, k, bad = 0; BYTE *b = malloc(n + 4096); memset(b, 0xA5, n + 4096); glGenTextures(1, &t3); glBindTexture(0x0DE1, t3); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600); glTexImage2D(0x0DE1, 0, 0x8058, 101, 67, 0, 0x1908, 0x1401, px);
        glPixelStorei(0x0D03, 1); glPixelStorei(0x0D04, 1); glGetTexImage(0x0DE1, 0, 0x1908, 0x1401, b); glPixelStorei(0x0D03, 0); glPixelStorei(0x0D04, 0); checks++; for (k = 0; k < 408; k++) if (b[k] != 0xA5) bad = 1; for (k = 408 + n; k < n + 4096; k++) if (b[k] != 0xA5) bad = 1;
        if (bad || memcmp(b + 408, px, n)) { fails++; fprintf(o, "FAIL read back with one row and one pixel skipped\n"); } free(b);
        glBindTexture(0x0DE1, t4); glTexImage2D(0x0DE1, 0, 0x8058, 64, 64, 0, 0x1908, 0x1401, mip); glPixelStorei(0x0CF2, 100); glPixelStorei(0x0CF3, 5); glPixelStorei(0x0D02, 100); glPixelStorei(0x0D03, 5); glGenerateMipmapEXT(0x0DE1); glPixelStorei(0x0CF2, 0); glPixelStorei(0x0CF3, 0); glPixelStorei(0x0D02, 0); glPixelStorei(0x0D03, 0);
        glClear(0x4000); show(t4, -1, -1, -0.9f, -0.85f); want("mipmaps with a row length set", 7, 7, 0x808080); }
    i = glGetError(); checks++; if (i) { fails++; fprintf(o, "FAIL glGetError %04x\n", i); }
    {   BOOL(WINAPI *dl)(HGLRC) = (void *)GetProcAddress(m, "wglDeleteContext"); mc(NULL, NULL); dl(rc); ReleaseDC(w, dc); DestroyWindow(w); }      /* not left to the driver's process detach */
    fprintf(o, "done, %d of %d failed\n", fails, checks); fclose(o); return fails;
}
