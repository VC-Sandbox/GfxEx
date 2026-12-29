/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLKILL.EXE <out> [modes]: does the driver give its video memory back when an OpenGL process ends hard? A window process and a drawing
 * process, as in Chromium; about 4 MB of textures; the free video memory (DirectDraw) is read before, during and 1.5 s after.
 * a: context deleted, then exit   b: exit without deleting   c: another thread ends the process while it draws
 * d: the window process ends the drawing one while it draws   e: the window process ends itself, the drawing one follows by itself (wait on the owner)
 * f: like d, then the window process ends itself at once   g: window destroyed first, then d
 * From here the drawing process ends itself from another thread while it draws, after:
 * h: the drawing thread has let the context go and deleted it   i: nothing but wglDeleteContext from the other thread
 * k: h, then FreeLibrary on the vendor's driver   l: h, then the driver's own DllMain(DLL_PROCESS_DETACH)
 * m: ExitProcess instead   n: h, then ExitProcess   o: drawing thread stopped, then the driver's DllMain alone
 * With GfxEx's layer next to the program as opengl32.dll:  q: context let go, not deleted, nothing else   p: the same, then GfxExEnding
 * r: the drawing thread itself calls GfxExEnding with its context current   s: GfxExEnding from another thread while drawing goes on
 * w: GfxExEnding from another thread, the drawing one waits with its context current   x: nothing of its own; the window process ends it from
 * outside, after a while (KernelEx-NG asks the process first)
 * The drawing thread waits with its context still current (Chromium's between two pictures); the other thread then:
 * t: calls the driver's DllMain alone   u: wglDeleteContext, then the driver's DllMain   v: like u, the drawing thread suspended first
 * Built as a modern program (subsystem 6.0, opengl32 delay-loaded) under KernelEx-NG with OpenGLLayer set, q shows whether KernelEx-NG calls it. */
#include <windows.h>
#include <stdio.h>
#include <tlhelp32.h>
#include <GL/gl.h>
typedef struct { DWORD caps, c2, c3, c4; } CAPS2;
static int freekb(void)
{
    typedef HRESULT (WINAPI *DC)(void *, void **, void *); static const GUID I2 = {0xB3A6F3E0,0x2B43,0x11CF,{0xA2,0xDE,0x00,0xAA,0x00,0xB9,0x33,0x56}};
    HMODULE m = LoadLibrary("DDRAW.DLL"); DC c = m ? (DC)GetProcAddress(m,"DirectDrawCreate") : 0; void **d = 0, **d2 = 0; DWORD cap = 0x10004000, t = 0, f = 0;
    if (!c || c(0,(void**)&d,0) < 0) return -1;
    if (((HRESULT (WINAPI *)(void*,const GUID*,void**))((void**)*d)[0])(d,&I2,(void**)&d2) >= 0) {
        ((HRESULT (WINAPI *)(void*,DWORD*,DWORD*,DWORD*))((void**)*d2)[23])(d2,&cap,&t,&f); ((ULONG (WINAPI *)(void*))((void**)*d2)[2])(d2); }
    ((ULONG (WINAPI *)(void*))((void**)*d)[2])(d); return (int)(f >> 10);
}
static volatile LONG stop, stopped, frames; static HANDLE drawer; static char note[300]; static const char *outf; static HDC dc; static HGLRC rc; static HANDLE owner; static int mode;
static HMODULE icd(void)      /* the module of this process that has the driver entry points */
{
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId()); MODULEENTRY32 m; HMODULE f = 0; m.dwSize = sizeof m;
    if (Module32First(h,&m)) do if (GetProcAddress(m.hModule,"DrvCreateContext") || GetProcAddress(m.hModule,"DrvSetContext")) { f = m.hModule; strcat(note," "); strcat(note,m.szModule); } while (Module32Next(h,&m));
    CloseHandle(h); return f;
}
static void say(void) { FILE *f = fopen(outf,"a"); if (f) { fprintf(f,"   %c: frames %ld, let go %ld,%s\n",mode,frames,stopped,note); fclose(f); } }
static void mod_of(FILE *f, DWORD a) { MEMORY_BASIC_INFORMATION q; char n[260]; if (VirtualQuery((void *)(ULONG_PTR)a,&q,sizeof q) && q.State == MEM_COMMIT && q.AllocationBase && GetModuleFileName((HMODULE)q.AllocationBase,n,260)) fprintf(f," %s+%lx",strrchr(n,'\\') ? strrchr(n,'\\')+1 : n,a-(DWORD)(ULONG_PTR)q.AllocationBase); }
static LONG WINAPI fault(EXCEPTION_POINTERS *x)
{
    FILE *f = fopen(outf,"a"); DWORD *s = (DWORD *)(ULONG_PTR)x->ContextRecord->Esp; int i;
    if (f) { fprintf(f,"   %c: FAULT %lx at %lx",mode,x->ExceptionRecord->ExceptionCode,x->ContextRecord->Eip); mod_of(f,x->ContextRecord->Eip); fprintf(f," address %lx, thread %lx, stack:",x->ExceptionRecord->NumberParameters > 1 ? (DWORD)x->ExceptionRecord->ExceptionInformation[1] : 0,GetCurrentThreadId());
        for (i = 0; i < 200 && !IsBadReadPtr(s+i,4); i++) mod_of(f,s[i]); fprintf(f,"\n"); fclose(f); }
    TerminateProcess(GetCurrentProcess(),3); return EXCEPTION_EXECUTE_HANDLER;
}
static DWORD WINAPI killer(LPVOID p)
{
    HMODULE d; (void)p; if (mode == 'e') WaitForSingleObject(owner,INFINITE); else while (frames < 40) Sleep(10);
    if (strchr("pqrsw",mode)) {
        void (WINAPI *e)(void) = (void (WINAPI *)(void))GetProcAddress(GetModuleHandle("opengl32.dll"),"GfxExEnding"); int i; DWORD t;
        if (mode != 's') { stop = mode == 'r' ? 3 : mode == 'w' ? 4 : 2; for (i = 0; i < 300 && !stopped; i++) Sleep(10); }
        t = GetTickCount(); if (e && mode != 'q' && mode != 'r') e(); sprintf(note," GfxExEnding %s, %lu ms",e ? "there" : "MISSING",GetTickCount()-t);
        say(); TerminateProcess(GetCurrentProcess(),0); }
    if (strchr("tuv",mode)) { int i; stop = 4; for (i = 0; i < 300 && !stopped; i++) Sleep(10); Sleep(100); if (mode == 'v') SuspendThread(drawer);
        if (mode != 't') sprintf(note," delete %d (%lu)",wglDeleteContext(rc),GetLastError()); }
    if (strchr("hkln",mode)) { int i; stop = 1; for (i = 0; i < 300 && !stopped; i++) Sleep(10); }
    if (mode == 'i') sprintf(note," delete %d",wglDeleteContext(rc));
    if (mode == 'k') { d = icd(); if (d) { int n = 0; while (n < 20 && FreeLibrary(d)) { n++; note[0] = 0; if (!icd()) break; } sprintf(note+strlen(note)," freed %d times",n); } }
    if (strchr("lotuv",mode)) { d = icd(); if (mode == 'o') SuspendThread(drawer);
        if (d) { BYTE *b = (BYTE*)d; DWORD e = *(DWORD*)(b + *(DWORD*)(b+0x3C) + 0x28); BOOL k = ((BOOL (WINAPI *)(HMODULE,DWORD,LPVOID))(b+e))(d,DLL_PROCESS_DETACH,(void*)1); sprintf(note+strlen(note)," detach %d",k); } }
    say(); if (mode == 'm' || mode == 'n') ExitProcess(0);
    TerminateProcess(GetCurrentProcess(),0); return 0;
}
static int draw(HWND w)
{
    PIXELFORMATDESCRIPTOR d = { sizeof d, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; DWORD t0, id; static BYTE px[512*512*4]; GLuint t[4]; int i;
    d.cAlphaBits = 8; d.cDepthBits = 24; d.cStencilBits = 8; dc = GetDC(w); SetPixelFormat(dc,ChoosePixelFormat(dc,&d),&d); rc = wglCreateContext(dc); if (!wglMakeCurrent(dc,rc)) return 9;
    glGenTextures(4,t); for (i = 0; i < 4; i++) { memset(px,i*60+40,sizeof px); glBindTexture(GL_TEXTURE_2D,t[i]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,512,512,0,GL_RGBA,GL_UNSIGNED_BYTE,px); }
    glEnable(GL_TEXTURE_2D); if (mode != 'a' && mode != 'b' && mode != 'd' && mode != 'f' && mode != 'g' && mode != 'x') { DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&drawer,0,FALSE,DUPLICATE_SAME_ACCESS); CloseHandle(CreateThread(0,0,killer,0,0,&id)); }
    for (t0 = GetTickCount(); GetTickCount()-t0 < (mode <= 'b' ? 3000u : 20000u);) {
        for (i = 0; i < 4; i++) { glBindTexture(GL_TEXTURE_2D,t[i]); glBegin(GL_QUADS); glTexCoord2f(0,0); glVertex2f(-1,-1); glTexCoord2f(1,0); glVertex2f(1,-1); glTexCoord2f(1,1); glVertex2f(1,1); glTexCoord2f(0,1); glVertex2f(-1,1); glEnd(); }
        SwapBuffers(dc); frames++;
        if (stop == 3) { void (WINAPI *e)(void) = (void (WINAPI *)(void))GetProcAddress(GetModuleHandle("opengl32.dll"),"GfxExEnding"); if (e) e(); stopped = 1; Sleep(8000); }
        if (stop == 4) { stopped = 1; Sleep(8000); }
        if (stop == 2) { wglMakeCurrent(0,0); stopped = 1; Sleep(8000); }
        if (stop) { wglMakeCurrent(0,0); wglDeleteContext(rc); stopped = 1; Sleep(8000); } }
    if (mode == 'a') { wglMakeCurrent(0,0); wglDeleteContext(rc); ReleaseDC(w,dc); }
    return 0;
}
static HWND win(void) { WNDCLASS q = {0}; q.style = CS_OWNDC; q.lpfnWndProc = DefWindowProc; q.hInstance = GetModuleHandle(0); q.lpszClassName = "GLKILL"; RegisterClass(&q); return CreateWindowEx(WS_EX_TOPMOST,"GLKILL","GLKILL",WS_POPUP|WS_VISIBLE,700,100,400,400,0,0,q.hInstance,0); }
static void pump(DWORD ms) { MSG m; DWORD t = GetTickCount(); while (GetTickCount()-t < ms) { while (PeekMessage(&m,0,0,0,PM_REMOVE)) DispatchMessage(&m); Sleep(5); } }
static HANDLE go(const char *a) { char s[400], me[260]; STARTUPINFO si = { sizeof si }; PROCESS_INFORMATION pi; GetModuleFileName(0,me,260); sprintf(s,"\"%s\" %s",me,a); if (!CreateProcess(0,s,0,0,TRUE,0,0,0,&si,&pi)) return 0; CloseHandle(pi.hThread); return pi.hProcess; }
int main(int c, char **v)
{
    if (c > 5 && !strcmp(v[1],"-d")) { outf = v[5]; mode = *v[2]; owner = (HANDLE)(ULONG_PTR)strtoul(v[4],0,16); SetUnhandledExceptionFilter(fault); return draw((HWND)(ULONG_PTR)strtoul(v[3],0,16)); }
    if (c > 3 && !strcmp(v[1],"-w")) { char a[300]; HANDLE me, h; HWND w = win(); mode = *v[2]; DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&me,SYNCHRONIZE,TRUE,0);
        sprintf(a,"-d %c %lx %lx %s",mode,(DWORD)(ULONG_PTR)w,(DWORD)(ULONG_PTR)me,v[3]); h = go(a); pump(2500); 
        if (mode == 'e') TerminateProcess(GetCurrentProcess(),1);
        if (mode == 'g') { DestroyWindow(w); pump(100); }
        if (mode == 'd' || mode == 'f' || mode == 'g' || mode == 'x') { DWORD t = GetTickCount(); TerminateProcess(h,0x80000003); WaitForSingleObject(h,3000); if (mode == 'x') { FILE *f = fopen(v[3],"a"); if (f) { fprintf(f,"   x: ended from outside, %lu ms\n",GetTickCount()-t); fclose(f); } } }
        if (mode == 'f') TerminateProcess(GetCurrentProcess(),1);
        WaitForSingleObject(h,8000); return 0; }
    { FILE *f = fopen(v[1],"w"); const char *m = c > 2 ? v[2] : "bhklmnoc"; fclose(f); for (; *m; m++) { char a[300]; int k0 = freekb(), k1, k2; HANDLE h; sprintf(a,"-w %c %s",*m,v[1]); h = go(a); Sleep(2000); k1 = freekb(); WaitForSingleObject(h,20000); Sleep(1500); k2 = freekb();
        f = fopen(v[1],"a"); fprintf(f,"%c: free %d KB, while drawing %d, after %d: %s%d KB\n",*m,k0,k1,k2,k2 < k0 ? "LOST " : "all back, ",k0-k2); fclose(f); } f = fopen(v[1],"a"); fprintf(f,"END\n"); fclose(f); }
    return 0;
}
