/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLREAD.EXE <out> [rounds]: is what glReadPixels returns what has just been drawn? Two windows in turn, each time in a new colour, the whole picture
 * is read. ATI's Windows 98 driver sometimes returns the result of the read before (of the other window). Ways: 0 just read   1 glFinish first
 * 2 read twice   3 read, glFinish, read   4 one pixel read, then the picture   5 one pixel, glFinish, the picture   6 glFinish, one pixel, glFinish, one pixel, the picture
 * wrong: every pixel compared; also how many of them were wholly the old picture. ms for the reading. */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
static unsigned buf[375*786];
int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR a, int sh)
{
    WNDCLASS q = {0}; PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; static const int W[2] = {342,375}, H[2] = {363,786}; HWND w[2]; HDC d[2]; HGLRC r[2]; int i, k, how, n = 200, j; char fn[260]; FILE *f; LARGE_INTEGER fq, t0, t1; (void)hp; (void)sh;
    if (sscanf(a,"%259s %d",fn,&n) < 1) return 1; f = fopen(fn,"w"); p.cAlphaBits = 8; q.lpfnWndProc = DefWindowProc; q.hInstance = hi; q.lpszClassName = "GLREAD"; q.style = CS_OWNDC; RegisterClass(&q); QueryPerformanceFrequency(&fq);
    for (i = 0; i < 2; i++) { w[i] = CreateWindowEx(WS_EX_TOPMOST,"GLREAD","",WS_POPUP|WS_VISIBLE,100+i*400,60,W[i],H[i],0,0,hi,0); d[i] = GetDC(w[i]); SetPixelFormat(d[i],ChoosePixelFormat(d[i],&p),&p); r[i] = wglCreateContext(d[i]); }
    for (how = 0; how < 7; how++) { int bad = 0, old = 0; double ms = 0, mx = 0; unsigned last = 0, one[2];
        for (k = 0; k < n; k++) { unsigned c = 0xFF000000 | ((k*37&255) << 16) | ((k*91&255) << 8) | (k&255), z; int wr = 0, ol = 0; double t; i = k&1; wglMakeCurrent(d[i],r[i]); glClearColor((c&255)/255.0f,(c>>8&255)/255.0f,(c>>16&255)/255.0f,1); glClear(GL_COLOR_BUFFER_BIT);
            QueryPerformanceCounter(&t0);
#define PIX glReadPixels(1,1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,one)
#define ALL glReadPixels(0,0,W[i],H[i],GL_RGBA,GL_UNSIGNED_BYTE,buf)
            if (how == 1 || how == 6) glFinish();
            if (how == 2 || how == 3) ALL;
            if (how >= 4) PIX;
            if (how == 3 || how >= 5) glFinish();
            if (how == 6) PIX;
            ALL; QueryPerformanceCounter(&t1); t = (t1.QuadPart-t0.QuadPart)*1000.0/fq.QuadPart; ms += t; if (t > mx) mx = t;
            for (j = 0; j < W[i]*H[i]; j++) { z = buf[j]; if (z != c) { wr++; ol += z == last; } } bad += wr != 0; old += wr && ol == W[i]*H[i]; last = c; SwapBuffers(d[i]); }
        fprintf(f,"way %d: wrong %d of %d (wholly the picture before: %d), %.1f ms, longest %.1f\n",how,bad,n,old,ms/n,mx); fflush(f); }
    fprintf(f,"END\n"); fclose(f); return 0;
}
