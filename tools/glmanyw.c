/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLMANYW.EXE <out> [way]: twenty windows, one after the other, each made and destroyed by another thread than the one that draws (as menus in a browser). Is the
 * twentieth still drawn by the card? ms of a clear of 375x786 in each. Ways: 0 context let go and deleted, then the window goes   1 the window goes while
 * its context is on, then another context comes on and it is deleted   2 another context comes on, the window goes, then deleted   3 one context for all windows
 * 4 like 1, and the context is put on the main window's DC once before it is deleted   5 like 1, the DC released before the window goes
 * 6 like 0, all windows made and destroyed by the drawing thread   7 like 0, never shown with SwapBuffers   8 like 0, the window drawn in only after 20 have been
 * opened and closed with a pixel format alone   9 like 0, the main window's context deleted and made again each time   a one window, hidden and shown again, resized
 * b like 0, pixel format without double buffering   c like 0, 5 windows open at once, then closed, four times
 * d like 1, the window's own thread sets its pixel format (OPENGL32 watches windows with a hook of the thread that does that)   e like d, only for the first window
 * f like 1, the window's own thread sets the format of a window nobody sees, once, before all others
 * g like 6, but every window gets another handle (a small window is made before each and stays)
 * h like 1, the window's own thread has a context of its own on, in a small window nobody sees   i the same, but it lets the context go at once
 * j like 1, the window's own thread puts a context on each new window for a moment   One process for each way: the count goes on in it. */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
static LARGE_INTEGER fq; static double now(void) { LARGE_INTEGER a; QueryPerformanceCounter(&a); return a.QuadPart*1000.0/fq.QuadPart; }
static DWORD ui; static HWND got; static int uifmt, uictx, uieach; static void fmt(HDC d); static HANDLE done;
static DWORD WINAPI uit(LPVOID p) { MSG m; (void)p; PeekMessage(&m,0,0,0,PM_NOREMOVE); SetEvent(done); while (GetMessage(&m,0,0,0) > 0) { if (m.message == WM_USER) { got = CreateWindowEx(WS_EX_TOPMOST,"GLMANYW","",WS_POPUP|WS_VISIBLE,850,40,375,786,0,0,GetModuleHandle(0),0); UpdateWindow(got); if (uifmt) { HDC x = GetDC(got); fmt(x); if (uieach) { HGLRC z = wglCreateContext(x); uictx = wglMakeCurrent(x,z); wglMakeCurrent(0,0); wglDeleteContext(z); } ReleaseDC(got,x); } SetEvent(done); } else if (m.message == WM_USER+2) { HWND x = CreateWindowEx(0,"GLMANYW","",WS_POPUP,0,0,16,16,0,0,GetModuleHandle(0),0); HDC y = GetDC(x); HGLRC z; fmt(y); z = wglCreateContext(y); uictx = wglMakeCurrent(y,z); if (m.wParam) wglMakeCurrent(0,0); SetEvent(done); } else if (m.message == WM_USER+1) { DestroyWindow((HWND)m.wParam); SetEvent(done); } else DispatchMessage(&m); } return 0; }
static HWND opn(void) { PostThreadMessage(ui,WM_USER,0,0); WaitForSingleObject(done,5000); return got; }
static void cls(HWND w) { PostThreadMessage(ui,WM_USER+1,(WPARAM)w,0); WaitForSingleObject(done,5000); }
static void fmt(HDC d) { PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; p.cAlphaBits = 8; SetPixelFormat(d,ChoosePixelFormat(d,&p),&p); }
int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR a, int sh)
{
    char fn[260], one = 0; HWND kept = 0; WNDCLASS q = {0}; HWND w, v; HDC d, e; HGLRC r, s; int how, k; FILE *f; if (sscanf(a,"%259s %c",fn,&one) < 1) return 1; f = fopen(fn,"w"); (void)hp; (void)sh; QueryPerformanceFrequency(&fq); q.lpfnWndProc = DefWindowProc; q.hInstance = hi; q.lpszClassName = "GLMANYW"; RegisterClass(&q);
    done = CreateEvent(0,0,0,0); CloseHandle(CreateThread(0,0,uit,0,0,&ui)); WaitForSingleObject(done,5000);
    w = CreateWindowEx(WS_EX_TOPMOST,"GLMANYW","",WS_POPUP|WS_VISIBLE,20,40,800,600,0,0,hi,0); d = GetDC(w); fmt(d); r = wglCreateContext(d); wglMakeCurrent(d,r); glClear(GL_COLOR_BUFFER_BIT); SwapBuffers(d);
    for (how = 0; how < 20; how++) { if (one ? how != (one >= 'a' ? one-'a'+10 : one-'0') : how > 5) continue; fprintf(f,"way %x:",how);
        if (how == 17 || how == 18) { PostThreadMessage(ui,WM_USER+2,how == 18,0); WaitForSingleObject(done,5000); fprintf(f," (context %d)",uictx); } uieach = how == 19;
        if (how == 15) { uifmt = 1; v = opn(); uifmt = 0; (void)v; }
        if (how == 8) for (k = 0; k < 20; k++) { v = opn(); e = GetDC(v); fmt(e); cls(v); }
        if (how == 12) { HWND vv[5]; HDC ee[5]; HGLRC ss[5]; int m; for (m = 0; m < 4; m++) { for (k = 0; k < 5; k++) { double t; vv[k] = opn(); ee[k] = GetDC(vv[k]); fmt(ee[k]); ss[k] = wglCreateContext(ee[k]); wglMakeCurrent(ee[k],ss[k]); glClear(GL_COLOR_BUFFER_BIT); glFinish(); t = now(); glClear(GL_COLOR_BUFFER_BIT); glFinish(); fprintf(f," %.1f",now()-t); SwapBuffers(ee[k]); } wglMakeCurrent(d,r); for (k = 0; k < 5; k++) { wglDeleteContext(ss[k]); cls(vv[k]); } fprintf(f," |"); } fprintf(f,"\n"); continue; }
        for (k = 0; k < 20; k++) { double t, b = 1e9; int j; BOOL sh1 = 1; if (how == 16) CreateWindowEx(0,"GLMANYW","",WS_POPUP,0,0,8,8,0,0,hi,0); if (how == 6 || how == 16) v = CreateWindowEx(WS_EX_TOPMOST,"GLMANYW","",WS_POPUP|WS_VISIBLE,850,40,375,786,0,0,hi,0); else if (how == 10 && kept) { v = kept; SetWindowPos(v,0,850,40,375-k*3,786-k*5,SWP_NOZORDER|SWP_SHOWWINDOW|SWP_NOACTIVATE); } else { uifmt = how == 13 || how == 19 || (how == 14 && !k); v = opn(); } if (how == 10) kept = v; e = GetDC(v); if (!uifmt) fmt(e); if (how == 3) s = r; else { s = wglCreateContext(e); sh1 = wglShareLists(r,s); } if (!wglMakeCurrent(e,s)) { fprintf(f," X"); }
            for (j = 0; j < 3; j++) { glClearColor(j*.3f,0,1,1); glFinish(); t = now(); glClear(GL_COLOR_BUFFER_BIT); glFinish(); t = now()-t; if (t < b) b = t; if (how != 7) SwapBuffers(e); } if (how == 6 || how == 16 || how == 1) fprintf(f," %lx",(DWORD)(ULONG_PTR)v); fprintf(f," %.1f%s",b,s && sh1 ? "" : "!"); fflush(f);
            if (how == 6 || how == 16) { wglMakeCurrent(d,r); wglDeleteContext(s); ReleaseDC(v,e); DestroyWindow(v); } if (how == 10) { wglMakeCurrent(d,r); wglDeleteContext(s); ShowWindow(v,SW_HIDE); }
            if (how == 9) { wglMakeCurrent(0,0); wglDeleteContext(s); wglDeleteContext(r); cls(v); r = wglCreateContext(d); wglMakeCurrent(d,r); }
            if (how == 0 || how == 7 || how == 8) { wglMakeCurrent(d,r); wglDeleteContext(s); cls(v); }
            if (how == 1 || how == 4 || (how >= 13 && how != 16)) { cls(v); if (how == 4) { wglMakeCurrent(d,s); glFinish(); } wglMakeCurrent(d,r); wglDeleteContext(s); }
            if (how == 2) { wglMakeCurrent(d,r); glClear(GL_COLOR_BUFFER_BIT); SwapBuffers(d); cls(v); wglDeleteContext(s); }
            if (how == 3) { cls(v); wglMakeCurrent(d,r); }
            if (how == 5) { ReleaseDC(v,e); cls(v); wglMakeCurrent(d,r); wglDeleteContext(s); }
            wglMakeCurrent(d,r); glClear(GL_COLOR_BUFFER_BIT); SwapBuffers(d); }
        fprintf(f,"\n"); fflush(f); }
    wglMakeCurrent(0,0); wglDeleteContext(r); fprintf(f,"END\n"); fclose(f); return 0;
}
