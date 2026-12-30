/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLRESIZE.EXE <out> <flags> [rounds] [MB]: one thread owns the window and changes its size, another one draws in it all the time, as in Chromium.
 * flags: 1 let the context go and take it back when the size is new   2 glFinish before that   4 a second, hidden window with a sharing context, drawn in every picture
 *        8 the window's style changes too (full screen: without frame)   16 copies out of the back buffer into a texture   32 no SwapBuffers, glFlush
 *        64 the size changes only while the drawing thread waits   128 the size does not change (control)   256 glFinish after the copy   512 glFinish before SwapBuffers
 *        1024 after a new size: SwapBuffers once before anything is copied   2048 the copies are made in the hidden window, which never changes its size
 *        4096 draws in a child window that always has the largest size   8192 a new context for every new size   16384 glCopyTexImage2D
 *        65536 with 4096: the child window is moved so that its lower edge stays at the window's lower edge (OpenGL counts from there)
 *        32768 the large size is one line lower than the screen
 * ATI's Windows 98 driver (Mobility Radeon 9000, 2026-12-29): with copies (16) it gets stuck after 3 to 9 size changes on a clean card, always when the window
 * grows, whatever is done round them (64, 1, 2, 256, 512, 1024, 2048, 8192, 16384, 32768); only a drawing window that keeps its size (4096) is fine. */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
static volatile LONG at, pics, stop, hold, held; static FILE *f; static int fl, nb; static int fresh; static HWND w, h, v; static unsigned px[1024*512]; static volatile LONG gone;
static void quad(float a, float b) { glBegin(GL_QUADS); glTexCoord2f(0,0); glVertex2f(-a,-b); glTexCoord2f(1,0); glVertex2f(a,-b); glTexCoord2f(1,1); glVertex2f(a,b); glTexCoord2f(0,1); glVertex2f(-a,b); glEnd(); }
static DWORD WINAPI gl(LPVOID z)
{
    PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; HWND g = v ? v : w; HDC d = GetDC(g), e = GetDC(h); HGLRC r, s; RECT q; int W = 0, H = 0, j, k = 0; GLuint big[64], c; (void)z; p.cAlphaBits = 8;
    SetPixelFormat(d,ChoosePixelFormat(d,&p),&p); SetPixelFormat(e,ChoosePixelFormat(e,&p),&p); r = wglCreateContext(d); s = wglCreateContext(e); wglShareLists(r,s); wglMakeCurrent(d,r); fprintf(f,"%s\n",glGetString(GL_RENDERER));
    for (j = 0; j < nb; j++) { glGenTextures(1,&big[j]); glBindTexture(GL_TEXTURE_2D,big[j]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1024,512,0,GL_RGBA,GL_UNSIGNED_BYTE,px); } glGenTextures(1,&c); glBindTexture(GL_TEXTURE_2D,c); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1024,512,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    while (!stop) { if (hold) { held = 1; Sleep(1); continue; } held = 0; if (v && (fl & 65536)) { static int ph; GetClientRect(w,&q); if (q.bottom != ph) { ph = q.bottom; SetWindowPos(v,0,0,ph-1050,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE); } } GetClientRect(g,&q);
        if (q.right != W || q.bottom != H) { W = q.right; H = q.bottom; fresh = 1; if ((fl & 8192) && k) { HGLRC o = r; r = wglCreateContext(d); wglShareLists(s,r); wglMakeCurrent(NULL,NULL); wglDeleteContext(o); wglMakeCurrent(d,r); } if (fl & 2) glFinish(); if ((fl & 1) && k) { wglMakeCurrent(NULL,NULL); wglMakeCurrent(d,r); } }
        k++; glViewport(0,0,W,H); glClearColor((k&15)/16.f,.3f,.3f,1); glClear(GL_COLOR_BUFFER_BIT); glEnable(GL_TEXTURE_2D);
        if ((fl & 1024) && fresh) { SwapBuffers(d); glClear(GL_COLOR_BUFFER_BIT); } fresh = 0;
        if (fl & 2048) { wglMakeCurrent(e,s); glViewport(0,0,1024,768); glClear(GL_COLOR_BUFFER_BIT); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D,big[0]); quad(.3f,.3f); glBindTexture(GL_TEXTURE_2D,c); glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,1000,500); wglMakeCurrent(d,r); glBindTexture(GL_TEXTURE_2D,c); quad(.9f,.9f); }
        if (fl & 16) { quad(.3f,.3f); glBindTexture(GL_TEXTURE_2D,c); if (fl & 16384) glCopyTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,0,0,1024,512,0); else glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,1000,500); if (fl & 256) glFinish(); quad(.9f,.9f); }
        for (j = 0; j < nb; j++) { glBindTexture(GL_TEXTURE_2D,big[j]); if (j == k % nb) glTexSubImage2D(GL_TEXTURE_2D,0,0,0,704,360,GL_RGBA,GL_UNSIGNED_BYTE,px); quad(.5f,.5f); }
        if (fl & 512) glFinish(); if (fl & 32) glFlush(); else SwapBuffers(d);
        if (fl & 4) { wglMakeCurrent(e,s); glViewport(0,0,300,300); glClear(GL_COLOR_BUFFER_BIT); glEnable(GL_TEXTURE_2D); quad(.5f,.5f); { unsigned x; glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&x); } wglMakeCurrent(d,r); }
        InterlockedIncrement(&pics); }
    gone = 1; return 0;
}
static void pump(DWORD ms) { DWORD t = GetTickCount(); MSG m; do { while (PeekMessage(&m,0,0,0,PM_REMOVE)) DispatchMessage(&m); Sleep(5); } while (GetTickCount() - t < ms); }
int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR a, int sh)
{
    WNDCLASS q = {0}; char fn[260]; int n = 40, mb = 20, k; LONG p0; DWORD t; (void)hp; (void)sh; if (sscanf(a,"%259s %d %d %d",fn,&fl,&n,&mb) < 2) return 1; f = fopen(fn,"w"); nb = mb/2; if (nb > 64) nb = 64; if (nb < 1) nb = 1;
    q.lpfnWndProc = DefWindowProc; q.hInstance = hi; q.lpszClassName = "GLRESIZE"; RegisterClass(&q); w = CreateWindowEx(0,"GLRESIZE","resize",WS_OVERLAPPEDWINDOW|WS_VISIBLE|WS_CLIPCHILDREN,10,0,1085,900,0,0,hi,0); h = CreateWindowEx(0,"GLRESIZE","",WS_POPUP,0,0,fl & 2048 ? 1024 : 512,fl & 2048 ? 768 : 800,0,0,hi,0); if (fl & 4096) v = CreateWindowEx(0,"GLRESIZE","",WS_CHILD|WS_VISIBLE,0,0,1400,1050,w,0,hi,0);
    CloseHandle(CreateThread(0,0,gl,0,0,&t)); pump(2000);
    for (k = 0; k < n; k++) { int in = !(k & 1); at = k; if (fl & 64) { hold = 1; t = GetTickCount(); while (!held && GetTickCount() - t < 5000) pump(5); }
        if (fl & 128) in = 0; if (fl & 8) SetWindowLong(w,GWL_STYLE,in ? WS_POPUP|WS_VISIBLE : WS_OVERLAPPEDWINDOW|WS_VISIBLE); SetWindowPos(w,0,in ? 0 : 10,0,in ? 1400 : 1085,in ? (fl & 32768 ? 1049 : 1050) : 900,SWP_NOZORDER|SWP_FRAMECHANGED); hold = 0;
        p0 = pics; t = GetTickCount(); do pump(50); while ((pics - p0 < 8 || GetTickCount() - t < 400) && GetTickCount() - t < 12000);
        if (pics - p0 < 8) { fprintf(f,"flags %d: STUCK after size change %d (%ld pictures in 12 s)\nEND\n",fl,k+1,pics-p0); fclose(f); TerminateProcess(GetCurrentProcess(),1); }
        if (GetTickCount() - t > 1500) fprintf(f,"size change %d: 8 pictures took %lu ms\n",k+1,GetTickCount()-t); }
    stop = 1; for (k = 0; k < 100 && !gone; k++) pump(50); fprintf(f,"flags %d: %d size changes done, %ld pictures\nEND\n",fl,n,pics); fclose(f); return 0;
}
