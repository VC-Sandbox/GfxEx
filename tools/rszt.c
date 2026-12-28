/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* RSZT.EXE <out>: which call makes the OpenGL driver notice a window's new height? Parent owns the window, a second process draws into it
 * (as Chromium's graphics process does) and, for comparison, the same within one process. Red strip on top, green below; the screen is read. */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
static const char *M[] = { "V draw", "V swap draw", "V swap V draw", "V swap other-V V draw", "V mc0 mc draw", "V mc0 mc other-V V draw", "mc0 mc V draw" };
#define NM 7
static HDC dc; static HGLRC rc; static HWND w;
static void V(int cw, int ch) { glViewport(0,0,cw,ch); glScissor(0,0,cw,ch); glEnable(GL_SCISSOR_TEST); }
static void quad(float a, float b) { glBegin(GL_QUADS); glVertex2f(-1,a); glVertex2f(1,a); glVertex2f(1,b); glVertex2f(-1,b); glEnd(); }
static void pic(int cw, int ch) { (void)cw; glColor3f(0,0.6f,0); quad(-1,1); glColor3f(1,0,0); quad(1-40.0f/ch,1); }
static int strip(int ch) { HDC s = GetDC(NULL); POINT p = {50,0}; int i, a = -1; ClientToScreen(w,&p); for (i = 0; i < ch; i++) { COLORREF c = GetPixel(s,p.x,p.y+i); if (GetRValue(c) > 200 && GetGValue(c) < 60) a = i; } ReleaseDC(NULL,s); return a; } /* last red line, 19 = right */
static void size(int h) { MSG m; int i; SetWindowPos(w,NULL,0,0,400,h,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE); for (i = 0; i < 10; i++) { while (PeekMessage(&m,NULL,0,0,PM_REMOVE)) DispatchMessage(&m); Sleep(20); } }
static void run(FILE *f, const char *who)
{
    PIXELFORMATDESCRIPTOR d = { sizeof d, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; int k, t, H[4] = { 440, 400, 460, 400 }; RECT r; BOOL b;
    d.cAlphaBits = 8; d.cDepthBits = 24; d.cStencilBits = 8; dc = GetDC(w); SetPixelFormat(dc,ChoosePixelFormat(dc,&d),&d); rc = wglCreateContext(dc); if (!wglMakeCurrent(dc,rc)) { fprintf(f,"no context\n"); return; }
    fprintf(f,"%s: %s\n",who,(const char*)glGetString(GL_RENDERER));
    for (k = 0; k < NM; k++) { fprintf(f,"  %-30s",M[k]); size(400); wglMakeCurrent(NULL,NULL); wglDeleteContext(rc); rc = wglCreateContext(dc); wglMakeCurrent(dc,rc); GetClientRect(w,&r); V(r.right,r.bottom); for (t = 0; t < 3; t++) { pic(r.right,r.bottom); SwapBuffers(dc); }
        for (t = 0; t < 4; t++) { int a, c, e, X, Y; size(H[t]); GetClientRect(w,&r); b = 9; X = r.right; Y = r.bottom;
            if (k!=6) V(X,Y);
            if (k==1||k==2||k==3) b = SwapBuffers(dc); if (k>=4) { wglMakeCurrent(NULL,NULL); wglMakeCurrent(dc,rc); }
            if (k==3||k==5) V(X-1,Y-1); if (k==2||k==3||k==5||k==6) V(X,Y);
            pic(X,Y); a = SwapBuffers(dc); Sleep(60); c = strip(Y); pic(X,Y); SwapBuffers(dc); Sleep(60); e = strip(Y);
            fprintf(f," | h%ld own %d swap %d line %d then %d",r.bottom,b,a,c,e); } fprintf(f,"\n"); fflush(f); }
    wglMakeCurrent(NULL,NULL); wglDeleteContext(rc); ReleaseDC(w,dc);
}
int main(int c, char **v)
{
    WNDCLASS q = {0}; FILE *f; MSG m; q.style = CS_OWNDC; q.lpfnWndProc = DefWindowProc; q.hInstance = GetModuleHandle(NULL); q.lpszClassName = "RSZT"; q.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    if (c > 2) { w = (HWND)(ULONG_PTR)strtoul(v[2],0,16); f = fopen(v[1],"a"); run(f,"window of another program"); fclose(f); return 0; }
    RegisterClass(&q); w = CreateWindowEx(WS_EX_TOPMOST,"RSZT","RSZT",WS_POPUP|WS_VISIBLE,700,100,400,400,0,0,q.hInstance,0);
    f = fopen(v[1],"w"); run(f,"own window"); fclose(f); DestroyWindow(w);
    w = CreateWindowEx(WS_EX_TOPMOST,"RSZT","RSZT",WS_POPUP|WS_VISIBLE,700,100,400,400,0,0,q.hInstance,0);
    { char s[400], me[260]; STARTUPINFO si = { sizeof si }; PROCESS_INFORMATION pi; DWORD t0 = GetTickCount(); GetModuleFileName(NULL,me,260); sprintf(s,"\"%s\" %s %lx",me,v[1],(DWORD)(ULONG_PTR)w);
      if (CreateProcess(NULL,s,0,0,0,0,0,0,&si,&pi)) while (WaitForSingleObject(pi.hProcess,5) == WAIT_TIMEOUT && GetTickCount()-t0 < 90000) while (PeekMessage(&m,NULL,0,0,PM_REMOVE)) DispatchMessage(&m); }
    f = fopen(v[1],"a"); fprintf(f,"END\n"); fclose(f); return 0;
}
