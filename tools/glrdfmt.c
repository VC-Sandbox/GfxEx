/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLRDFMT.EXE <out>: how long does it take to move a picture from the back buffer into a texture, in each way there is? 672x416 and 256x256.
 * copy = glCopyTexSubImage2D; otherwise glReadPixels in the given format, then glTexSubImage2D in the same one. Microseconds: read, hand over, and until the chip is ready;
 * same = the texture, drawn and read again, shows what was in the back buffer (largest difference per channel). */
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <io.h>
static FILE *o; static LARGE_INTEGER F; static BYTE m[1024 * 1024 * 4], a[1024 * 1024 * 4], b[1024 * 1024 * 4];
static double us(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart * 1e6 / F.QuadPart; }
static LRESULT CALLBACK wp(HWND w, UINT c, WPARAM x, LPARAM y) { return DefWindowProcA(w, c, x, y); }
static void scene(int w, int h)
{
    int i; glDisable(GL_TEXTURE_2D); glClearColor(.2f, .4f, .7f, 1); glClear(GL_COLOR_BUFFER_BIT);
    glBegin(GL_TRIANGLES); for (i = 0; i < 60; i++) { glColor4f((i * 37 % 97) / 97.f, (i * 53 % 89) / 89.f, (i * 71 % 83) / 83.f, 1); glVertex2i(i * 31 % w, i * 47 % h); glVertex2i((i * 31 + 90) % w, i * 29 % h); glVertex2i(i * 17 % w, (i * 47 + 70) % h); } glEnd(); glColor4f(1, 1, 1, 1);
}
int main(int c, char **v)
{
    static const struct { const char *n; GLenum f, t; int bp; } W[] = { { "copy", 0, 0, 0 }, { "RGBA 8888", GL_RGBA, GL_UNSIGNED_BYTE, 4 }, { "BGRA 8888", 0x80E1, GL_UNSIGNED_BYTE, 4 }, { "BGRA 8888 rev", 0x80E1, 0x8367, 4 }, { "RGB 565", GL_RGB, 0x8363, 2 }, { "BGRA 4444 rev", 0x80E1, 0x8365, 2 } };
    static const int S[2][2] = { { 672, 416 }, { 256, 256 } };
    WNDCLASSA k = { CS_OWNDC, wp, 0, 0, GetModuleHandleA(NULL), 0, 0, 0, 0, "glrdfmt" }; HWND w; HDC dc; PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, 0, 32 }; int i, s, r; unsigned t;
    o = fopen(c > 1 ? v[1] : "GLRDFMT.TXT", "w"); if (!o) return 1; QueryPerformanceFrequency(&F); RegisterClassA(&k);
    w = CreateWindowA("glrdfmt", "glrdfmt", WS_POPUP | WS_VISIBLE, 0, 0, 1024, 768, 0, 0, k.hInstance, 0); dc = GetDC(w); SetPixelFormat(dc, ChoosePixelFormat(dc, &p), &p); wglMakeCurrent(dc, wglCreateContext(dc));
    fprintf(o, "%s\n", glGetString(GL_RENDERER)); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 1024, 0, 768, -1, 1); glPixelStorei(GL_PACK_ALIGNMENT, 4); glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (s = 0; s < 2; s++) for (i = 0; i < 6; i++) {
        int x = S[s][0], y = S[s][1], j, d = 0; double q[3] = { 0, 0, 0 }, t0, t1, t2, t3; GLenum e;
        glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024, 512, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL); while (glGetError()) ;
        for (r = 0; r < 12; r++) {
            scene(x, y); glFinish(); t0 = us();
            if (!W[i].bp) { glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, x, y); t1 = t2 = us(); }
            else { glReadPixels(0, 0, x, y, W[i].f, W[i].t, m); t1 = us(); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, W[i].f, W[i].t, m); t2 = us(); }
            glFinish(); t3 = us(); if (r > 1) { q[0] += t1 - t0; q[1] += t2 - t1; q[2] += t3 - t2; }
        }
        e = glGetError(); glReadPixels(0, 0, x, y, GL_RGBA, GL_UNSIGNED_BYTE, a); glClear(GL_COLOR_BUFFER_BIT); glEnable(GL_TEXTURE_2D); glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2i(0, 0); glTexCoord2f(x / 1024.f, 0); glVertex2i(x, 0); glTexCoord2f(x / 1024.f, y / 512.f); glVertex2i(x, y); glTexCoord2f(0, y / 512.f); glVertex2i(0, y); glEnd(); glFinish(); glReadPixels(0, 0, x, y, GL_RGBA, GL_UNSIGNED_BYTE, b);
        for (j = 0; j < x * y * 4; j++) if ((j & 3) != 3 && abs(a[j] - b[j]) > d) d = abs(a[j] - b[j]);
        fprintf(o, "%4dx%-4d %-14s read %7.0f  hand over %7.0f  ready %7.0f  = %7.0f us, largest difference %d, error %x\n", x, y, W[i].n, q[0] / 10, q[1] / 10, q[2] / 10, (q[0] + q[1] + q[2]) / 10, d, e); fflush(o); _commit(_fileno(o));
        SwapBuffers(dc); glDeleteTextures(1, &t);
    }
    fprintf(o, "END\n"); fclose(o); return 0;
}
