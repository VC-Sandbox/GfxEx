/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLBACK2.EXE <out>: like GLBACK (holes in a texture that was filled by a copy, when the driver gives it back): which sizes, formats and kinds of texture are safe? */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
static unsigned px[1024*1024]; static FILE *f;
static int one(GLenum tg, GLenum in, int W, int H, int x, int y, int mode)       /* mode 1 mipmaps made by the driver   2 all levels given   3 priority 1   4 read back and given again   5 made as mode 0, then drawn from another context */
{
    int j, r, bad = 0, n = 0; for (r = 0; r < 2; r++) { GLuint t; unsigned c = 0xFF000040 + r*0x30; int b = 0; n = (x-1)*(y-1);
        while (glGetError()) ; glClearColor((c&255)/255.f,0,0,1); glClear(GL_COLOR_BUFFER_BIT); glGenTextures(1,&t); glBindTexture(tg,t); glTexParameteri(tg,GL_TEXTURE_MIN_FILTER,mode == 1 || mode == 2 ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR); if (mode == 1) glTexParameteri(tg,0x8191,1); if (mode == 3) glTexParameterf(tg,GL_TEXTURE_PRIORITY,1.f); ZeroMemory(px,sizeof px);
        glTexImage2D(tg,0,in,W,H,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL); if (mode == 2) { int a = W, e = H, l = 0; while (a > 1 || e > 1) { a = a > 1 ? a/2 : 1; e = e > 1 ? e/2 : 1; glTexImage2D(tg,++l,in,a,e,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL); } } if (glGetError()) return -1;
        if (mode == 4) { glReadPixels(0,0,x,y,GL_RGBA,GL_UNSIGNED_BYTE,px); glPixelStorei(GL_UNPACK_ROW_LENGTH,0); glTexSubImage2D(tg,0,0,0,x,y,GL_RGBA,GL_UNSIGNED_BYTE,px); ZeroMemory(px,sizeof px); } else glCopyTexSubImage2D(tg,0,0,0,0,0,x,y);
        if (glGetError()) return -2; glGetTexImage(tg,0,GL_RGBA,GL_UNSIGNED_BYTE,px); for (j = 0; j < W*H; j++) if (j%W < x-1 && j/W < y-1 && abs((int)(px[j]&255)-(int)(c&255)) > 10) b++; if (b > bad) bad = b; glDeleteTextures(1,&t); }
    return (int)(bad*100.0/n+.999);
}
int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR a, int sh)
{
    static const int S[][2] = { {128,256},{128,512},{128,1024},{64,256},{64,1024},{32,1024},{256,64},{256,32},{256,16},{512,32},{512,16},{256,512},{1024,64} }; static const struct { GLenum f; const char *n; } F[] = { {0x8058,"RGBA8"},{0x8051,"RGB8"},{0x8057,"RGB5_A1"},{0x8056,"RGBA4"},{0x8050,"RGB5"},{0x1908,"RGBA"} };
    WNDCLASS q = {0}; PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; HWND w; HDC d; int i, m; (void)hp; (void)sh; f = fopen(a,"w"); if (!f) return 1;
    p.cAlphaBits = 8; q.lpfnWndProc = DefWindowProc; q.hInstance = hi; q.lpszClassName = "GLBACK2"; q.style = CS_OWNDC; RegisterClass(&q); w = CreateWindowEx(WS_EX_TOPMOST,"GLBACK2","",WS_POPUP|WS_VISIBLE,20,0,1024,1024,0,0,hi,0); d = GetDC(w); SetPixelFormat(d,ChoosePixelFormat(d,&p),&p); wglMakeCurrent(d,wglCreateContext(d)); fprintf(f,"%s\n%s\n",glGetString(GL_RENDERER),strstr((const char *)glGetString(GL_EXTENSIONS),"texture_rectangle") ? "rectangles: yes" : "rectangles: no"); glDisable(GL_DITHER);
    fprintf(f,"sizes:"); for (i = 0; i < 13; i++) fprintf(f," %dx%d %d%%",S[i][0],S[i][1],one(GL_TEXTURE_2D,GL_RGBA8,S[i][0],S[i][1],S[i][0],S[i][1],0)); fprintf(f,"\n"); fflush(f);
    fprintf(f,"formats 256x256:"); for (i = 0; i < 6; i++) fprintf(f," %s %d%%",F[i].n,one(GL_TEXTURE_2D,F[i].f,256,256,256,256,0)); fprintf(f,"\n"); fflush(f);
    fprintf(f,"modes 256x256 / 1024x512:"); for (m = 0; m < 5; m++) fprintf(f," %d: %d%% %d%%",m,one(GL_TEXTURE_2D,GL_RGBA8,256,256,256,256,m),one(GL_TEXTURE_2D,GL_RGBA8,1024,512,1000,500,m)); fprintf(f,"\n"); fflush(f);
    fprintf(f,"rectangle: 130x130 %d%% 256x256 %d%% 700x500 %d%% 1000x900 %d%%\n",one(0x84F5,GL_RGBA8,130,130,130,130,0),one(0x84F5,GL_RGBA8,256,256,256,256,0),one(0x84F5,GL_RGBA8,700,500,700,500,0),one(0x84F5,GL_RGBA8,1000,900,1000,900,0)); fflush(f);
    {   LARGE_INTEGER q0, q1, fq; int z[] = { 130,256,512 }; QueryPerformanceFrequency(&fq); for (i = 0; i < 3; i++) for (m = 0; m < 2; m++) { GLuint t; int k; glGenTextures(1,&t); glBindTexture(GL_TEXTURE_2D,t); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,512,512,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL); glFinish(); QueryPerformanceCounter(&q0); for (k = 0; k < 20; k++) if (m) { glReadPixels(0,0,z[i],z[i],GL_RGBA,GL_UNSIGNED_BYTE,px); glTexSubImage2D(GL_TEXTURE_2D,0,0,0,z[i],z[i],GL_RGBA,GL_UNSIGNED_BYTE,px); } else glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,z[i],z[i]); glFinish(); QueryPerformanceCounter(&q1); fprintf(f,"%s %dx%d: %.2f ms\n",m ? "read and given" : "copy",z[i],z[i],(q1.QuadPart-q0.QuadPart)*50.0/fq.QuadPart); glDeleteTextures(1,&t); } }
    fprintf(f,"END\n"); fclose(f); return 0;
}
