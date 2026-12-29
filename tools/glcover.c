/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLCOVER.EXE <out>: what does showing a picture cost when another window covers a part of the OpenGL window, and is the screen right?
 * 1080x800 window. Ways: copy with glCopyPixels to the front, SwapBuffers with glAddSwapHintRectWIN on three areas, plain SwapBuffers; each free, covered, covered by a
 * window with round corners (16 visible rectangles), that window moved, free again. ms per picture; then a picture in new colours is shown and the
 * screen is read: places that are wrong (in the hinted area, in all) and places of the covering window that were drawn over. */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
static LARGE_INTEGER fq; static double now(void) { LARGE_INTEGER a; QueryPerformanceCounter(&a); return a.QuadPart*1000.0/fq.QuadPart; }
static void pump(int ms) { MSG m; DWORD t = GetTickCount(); do { while (PeekMessage(&m,0,0,0,PM_REMOVE)) DispatchMessage(&m); Sleep(5); } while (GetTickCount()-t < (DWORD)ms); }
static HWND mk(const char *c, int x, int y, int w, int h) { HWND v = CreateWindowEx(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,c,c,WS_POPUP|WS_VISIBLE,x,y,w,h,0,0,GetModuleHandle(0),0); UpdateWindow(v); return v; }
static HGLRC ctx(HDC d) { PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; p.cAlphaBits = 8; p.cDepthBits = 24; p.cStencilBits = 8; SetPixelFormat(d,ChoosePixelFormat(d,&p),&p); return wglCreateContext(d); }
static FILE *f; static int hx = 100, hy = 100, hw = 200, hh = 200; static int how, look = 1; static COLORREF Kt, Kb; static int inh, inhbad;
/* on a change of the visible part: 5 swap, then context off/on   6 context off/on for this and the next two pictures, copies   7 swap and off/on, for this and the next two
 * 8 always a swap, with glAddSwapHintRectWIN on 200x200   9 copy, front drawn through glDrawBuffer(FRONT) after off/on every time */
static int copies, swaps;
static void cyc(HDC d) { HGLRC rc = wglGetCurrentContext(); glFinish(); wglMakeCurrent(0,0); wglMakeCurrent(d,rc); }
static void show(HDC d)
{
    static HRGN old; static int (WINAPI *rr)(HDC,HRGN,int); static void (WINAPI *hint)(int,int,int,int); static HWND ow; static int left; HWND w = WindowFromDC(d); RECT q; HRGN n = CreateRectRgn(0,0,0,0); int k, same;
    if (how == 8) { if (!hint) hint = (void*)wglGetProcAddress("glAddSwapHintRectWIN"); if (hint) hint(hx,hy,hw,hh); DeleteObject(n); SwapBuffers(d); swaps++; return; }
    if (!rr) rr = (void*)GetProcAddress(GetModuleHandle("GDI32"),"GetRandomRgn"); if (!old) old = CreateRectRgn(0,0,0,0);
    k = rr(d,n,4); same = w == ow && EqualRgn(n,old); if (k > 0 && !same) { ow = w; CombineRgn(old,n,0,RGN_COPY); left = 3; } k = GetRegionData(n,0,NULL) > sizeof(RGNDATAHEADER)+sizeof(RECT); DeleteObject(n);
    if (how == 5 && left == 3) { left = 0; SwapBuffers(d); cyc(d); swaps++; return; }
    if (how == 7) { DeleteObject(0); SwapBuffers(d); swaps++; return; }
    if (!k) { SwapBuffers(d); swaps++; return; }
    if (how == 9 || (how == 6 && left)) { if (left) left--; cyc(d); }
    glDrawBuffer(GL_FRONT); glDisable(GL_BLEND); glRasterPos2f(-1,-1); GetClientRect(w,&q); glCopyPixels(0,0,q.right,q.bottom,GL_COLOR); glDrawBuffer(GL_BACK); glFlush(); copies++;
}
static void run(const char *n, HDC a, HGLRC ra, HDC b, HGLRC rb)
{
    int i; double t[4], s[3] = {0,0,0}, mx = 0, all = now(); wglMakeCurrent(a,ra); pump(150); glFinish(); all = now();
    for (i = 0; i < 12; i++) { float c = (i&15)/16.0f;
        if (b) { wglMakeCurrent(b,rb); glClearColor(0,c,1,1); glClear(GL_COLOR_BUFFER_BIT); SwapBuffers(b); wglMakeCurrent(a,ra); }
        t[0] = now(); glClearColor(c,0,0,1); glClear(GL_COLOR_BUFFER_BIT); glColor3f(0,c,0); glBegin(GL_QUADS); glVertex2f(-1,-1); glVertex2f(1,-1); glVertex2f(1,1); glVertex2f(-1,1); glEnd(); glFinish();
        t[1] = now(); show(a); t[2] = now(); glFinish(); t[3] = now(); s[0] += t[1]-t[0]; s[1] += t[2]-t[1]; s[2] += t[3]-t[2]; if (t[3]-t[0] > mx) mx = t[3]-t[0]; }
    if (look) {      /* the picture on the screen: a known colour in a pattern; every place outside the covering windows must have it, none inside */
        HDC sc = GetDC(NULL); int x, y, out = 0, badout = 0, in = 0, badin = 0; RECT wr; GetWindowRect(WindowFromDC(a),&wr); { static int turn; turn++; Kt = turn&1 ? RGB(255,255,0) : RGB(0,255,255); Kb = turn&2 ? RGB(255,0,255) : RGB(0,0,255); } glClearColor(GetRValue(Kb)/255.0f,GetGValue(Kb)/255.0f,GetBValue(Kb)/255.0f,1); glClear(GL_COLOR_BUFFER_BIT); glColor3f(GetRValue(Kt)/255.0f,GetGValue(Kt)/255.0f,GetBValue(Kt)/255.0f); glBegin(GL_QUADS); glVertex2f(-1,0); glVertex2f(1,0); glVertex2f(1,1); glVertex2f(-1,1); glEnd(); show(a); glFinish(); Sleep(30);
        for (y = wr.top+3; y < wr.bottom-2 && y < GetSystemMetrics(SM_CYSCREEN); y += 9) for (x = wr.left+3; x < wr.right-2 && x < GetSystemMetrics(SM_CXSCREEN); x += 9) { POINT p = {x,y}; HWND h = WindowFromPoint(p); COLORREF k = GetPixel(sc,x,y); int mine = k == (y-wr.top < 400 ? Kt : Kb); if (y-wr.top > 396 && y-wr.top < 404) continue; if (h == WindowFromDC(a)) { int cx = x-wr.left, cy = wr.bottom-1-y; out++; badout += !mine; if (cx >= hx+2 && cx < hx+hw-2 && cy >= hy+2 && cy < hy+hh-2) { inh++; inhbad += !mine; } } else { in++; badin += k == Kt || k == Kb; } }
        ReleaseDC(NULL,sc); fprintf(f,"  screen: hint area %d, %d wrong; ",inh,inhbad); inh = inhbad = 0; fprintf(f,"%d places of the picture, %d wrong; %d places of windows over it, %d drawn over\n",out,badout,in,badin); }
    all = now()-all; fprintf(f,"%-44s draw %5.1f swap %5.1f after %5.1f | per picture %5.1f, longest %5.1f; copies %d swaps %d\n",n,s[0]/12,s[1]/12,s[2]/12,all/12,mx,copies,swaps); copies = swaps = 0; fflush(f);
}
int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR a, int sh)
{
    WNDCLASS q = {0}; HWND w, c1, c2, c3, g; HDC d, e; HGLRC r, r2; BOOL (WINAPI *iv)(int); (void)hp; (void)sh; QueryPerformanceFrequency(&fq);
    q.lpfnWndProc = DefWindowProc; q.hInstance = hi; q.lpszClassName = "GLCOVER"; q.style = CS_OWNDC; RegisterClass(&q); q.lpszClassName = "COVER"; q.style = 0; q.hbrBackground = (HBRUSH)(COLOR_BTNFACE+1); RegisterClass(&q);
    f = fopen(a,"w"); w = mk("GLCOVER",20,20,1080,800); d = GetDC(w); r = ctx(d); wglMakeCurrent(d,r); fprintf(f,"%s, %s\n",glGetString(GL_RENDERER),glGetString(GL_VERSION)); iv = (void*)wglGetProcAddress("wglSwapIntervalEXT");
    (void)iv; (void)c3; fprintf(f,"swap hint: %p\nextensions: %s\n",wglGetProcAddress("glAddSwapHintRectWIN"),glGetString(GL_EXTENSIONS));
    { static const struct { int w, x, y, a, b; const char *n; } W[] = { {6,100,100,200,200,"copy"}, {8,100,100,200,200,"hint 200x200"}, {8,20,320,836,470,"hint 836x470 (film)"}, {8,0,0,1080,800,"hint whole window"}, {7,0,0,0,0,"swap"} }; int k; HRGN g1;
      for (k = 0; k < 5; k++) { how = W[k].w; hx = W[k].x; hy = W[k].y; hw = W[k].a; hh = W[k].b; fprintf(f,"-- %s\n",W[k].n); g1 = CreateRoundRectRgn(0,0,343,364,28,28); run("free",d,r,0,0); c1 = mk("COVER",713,76,342,363); run("covered",d,r,0,0); SetWindowRgn(c1,g1,TRUE); run("16 rectangles",d,r,0,0);
        SetWindowPos(c1,HWND_TOPMOST,200,300,342,363,SWP_NOACTIVATE); run("moved into the hint area",d,r,0,0); DestroyWindow(c1); run("free again",d,r,0,0); } (void)c2; }
    how = 5; g = mk("GLCOVER",1120,40,180,60); e = GetDC(g); r2 = ctx(e);
    wglMakeCurrent(0,0); wglDeleteContext(r2); wglDeleteContext(r); fprintf(f,"END\n"); fclose(f); return 0;
}
