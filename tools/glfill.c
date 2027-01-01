/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLFILL.EXE <out> <flags> [seconds]: more textures than the card can hold come and go while it draws, as when a browser loads a page. Does the chip hang?
 * flags: 1 textures get their contents from the processor (glTexSubImage2D)   2 by copies out of the back buffer (glCopyTexSubImage2D)
 *        4 glFinish before a texture is made or deleted   8 all textures are made at the start, none later (control)   16 only as many as fit (12 MB, control)
 *        32 sizes as in Chromium (tiles 512x256, areas 1024x1024, 1024x256, 512x1024)   64 a new texture only every 20th picture
 * 128: something else: a small mask (128x128, one channel) is made anew for every figure and drawn at once over a second texture, as GfxEx did for a browser's loading
 *        circle; +256: made once, only its contents are given again   +512 glFinish before each is made
 * One line per 5 seconds, each written to the disk at once, so the last one tells how far it came. */
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <io.h>
#define NT 64
static FILE *o; static unsigned id[NT]; static int tw[NT], th[NT]; static DWORD seed = 12345, buf[1024 * 1024];
static DWORD rnd(DWORD n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
static LRESULT CALLBACK wp(HWND w, UINT m, WPARAM a, LPARAM b) { return DefWindowProcA(w, m, a, b); }
static void mk(int i, int fl)
{
    static const int S[6][2] = { { 512, 256 }, { 512, 256 }, { 512, 256 }, { 1024, 1024 }, { 1024, 256 }, { 512, 1024 } }; int k = fl & 32 ? rnd(6) : 3, w = S[k][0], h = S[k][1], y;
    if (fl & 4) glFinish();
    if (id[i]) glDeleteTextures(1, &id[i]);
    glGenTextures(1, &id[i]); glBindTexture(GL_TEXTURE_2D, id[i]); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw[i] = w, th[i] = h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    if (fl & 1) for (y = 0; y < h; y += 256) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, w, h - y < 256 ? h - y : 256, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    if (fl & 2) glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
}
static void quad(float x, float y, float w, float h) { glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(x, y); glTexCoord2f(1, 0); glVertex2f(x + w, y); glTexCoord2f(1, 1); glVertex2f(x + w, y + h); glTexCoord2f(0, 1); glVertex2f(x, y + h); glEnd(); }
/* flag 128: 32 masks in turn, 12 figures a picture, each a rectangle with a soft edge (8 corners, 30 indices) */
typedef void (WINAPI *P_U)(GLenum); typedef void (WINAPI *P_CP)(GLenum);
static int masks(HDC dc, int fl, int secs)
{
    static const unsigned short ix[30] = { 0,1,2, 2,1,3, 0,4,1, 4,5,1, 0,6,4, 0,2,6, 2,3,6, 3,7,6, 1,5,3, 3,5,7 }; static unsigned char m[128 * 128]; unsigned t[32], page; int i, k, n = 0, pics = 0; DWORD t0, t1; MSG q;
    P_U at = (P_U)wglGetProcAddress("glActiveTextureARB"); P_CP ct = (P_CP)wglGetProcAddress("glClientActiveTextureARB"); if (!at || !ct) return 1;
    for (i = 0; i < 128 * 128; i++) m[i] = (unsigned char)(i * 7); glGenTextures(32, t); glGenTextures(1, &page); glBindTexture(GL_TEXTURE_2D, page); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 512, 512, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glPixelStorei(GL_UNPACK_ALIGNMENT, 1); t0 = t1 = GetTickCount();
    while (GetTickCount() - t0 < (DWORD)secs * 1000) {
        while (PeekMessageA(&q, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&q);
        glClear(GL_COLOR_BUFFER_BIT);
        for (k = 0; k < 12; k++, n++) {
            float p[8][2], a[8][2], b[8][2], x = -1 + (k % 4) * .5f, y = -1 + (k / 4) * .6f; int w = 40 + rnd(80), h = 40 + rnd(80), j = n & 31; i = n;
            at(0x84C0); glBindTexture(GL_TEXTURE_2D, t[j]); if (fl & 512) glFinish();
            if (!(fl & 256) || n < 32) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 0, 0x804B, 128, 128, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL); }
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_LUMINANCE, GL_UNSIGNED_BYTE, m);
            for (i = 0; i < 8; i++) { float e = i < 4 ? .05f : 0, u = (float)(i & 1), v = (float)(i >> 1 & 1); u = u ? 1 - e : e; v = v ? 1 - e : e; p[i][0] = x + u * .4f; p[i][1] = y + v * .5f; a[i][0] = u; a[i][1] = v; b[i][0] = u * w / 128; b[i][1] = v * h / 128; }
            at(0x84C1); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, t[j]); at(0x84C0); glBindTexture(GL_TEXTURE_2D, page);
            glEnableClientState(GL_VERTEX_ARRAY); glVertexPointer(2, GL_FLOAT, 0, p); ct(0x84C0); glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(2, GL_FLOAT, 0, a); ct(0x84C1); glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(2, GL_FLOAT, 0, b);
            glDrawElements(GL_TRIANGLES, 30, GL_UNSIGNED_SHORT, ix); at(0x84C1); glDisable(GL_TEXTURE_2D); at(0x84C0);
        }
        SwapBuffers(dc); pics++;
        if (GetTickCount() - t1 >= 5000) { fprintf(o, "%3lu s: %d pictures, %d masks, error %x\n", (GetTickCount() - t0) / 1000, pics, n, glGetError()); fflush(o); FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(o))); t1 = GetTickCount(); }
    }
    fprintf(o, "END flags %d: %d pictures, %d masks\n", fl, pics, n); return 0;
}
int main(int c, char **v)
{
    WNDCLASSA k = { 0 }; HWND w; HDC dc; HGLRC rc; PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, 0, 32, 0, 0, 0, 0, 0, 0, 8 }; MSG m; int fl, secs, i, n, pics = 0, made = 0, slow = 0; DWORD t0, t1, t, u, worst = 0; size_t q;
    if (c < 3 || !(o = fopen(v[1], "a"))) return 2;
    fl = atoi(v[2]); secs = c > 3 ? atoi(v[3]) : 60; for (q = 0; q < sizeof buf / 4; q++) buf[q] = 0xFF000000u | (DWORD)q * 2654435761u >> 8;
    k.lpfnWndProc = wp; k.lpszClassName = "GLFILL"; k.style = CS_OWNDC; RegisterClassA(&k); w = CreateWindowA("GLFILL", "GLFILL", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(0), GetSystemMetrics(1), 0, 0, 0, 0); dc = GetDC(w);
    SetPixelFormat(dc, ChoosePixelFormat(dc, &p), &p); rc = wglCreateContext(dc); wglMakeCurrent(dc, rc); glEnable(GL_TEXTURE_2D);
    fprintf(o, "== flags %d, %s\n", fl, (const char *)glGetString(GL_RENDERER)); fflush(o);
    if (fl & 128) { n = masks(dc, fl, secs); fclose(o); wglMakeCurrent(0, 0); wglDeleteContext(rc); return n; }
    n = fl & 16 ? (fl & 32 ? 8 : 3) : (fl & 32 ? 48 : 14); glClearColor(.2f, .4f, .6f, 1); glClear(GL_COLOR_BUFFER_BIT); for (i = 0; i < n; i++) mk(i, fl);
    t0 = t1 = GetTickCount();
    while ((t = GetTickCount()) - t0 < (DWORD)secs * 1000) {
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
        glClear(GL_COLOR_BUFFER_BIT); for (i = 0; i < n; i++) { glBindTexture(GL_TEXTURE_2D, id[i]); quad(-1 + (i % 8) * .25f, -1 + (i / 8 % 4) * .5f, .25f, .5f); }
        if (!(fl & 8) && (!(fl & 64) || pics % 20 == 0)) { mk(rnd(n), fl); made++; }
        else if (fl & 2) { i = rnd(n); glBindTexture(GL_TEXTURE_2D, id[i]); glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, tw[i], th[i]); }
        SwapBuffers(dc); pics++; u = GetTickCount() - t; if (u > worst) worst = u; if (u > 100) slow++;
        if (GetTickCount() - t1 >= 5000) { fprintf(o, "%3lu s: %d pictures, %d textures made, slowest %lu ms, over 100 ms: %d, error %x\n", (GetTickCount() - t0) / 1000, pics, made, worst, slow, glGetError()); fflush(o); FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(o))); t1 = GetTickCount(); worst = 0; }
    }
    fprintf(o, "END flags %d: %d pictures, %d textures\n", fl, pics, made); fclose(o); wglMakeCurrent(0, 0); wglDeleteContext(rc); return 0;
}
