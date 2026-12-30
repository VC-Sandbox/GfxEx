/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GLBACK.EXE <out>: a texture gets a copy of the back buffer; does the driver give it back whole (glGetTexImage; it goes the same way when it moves a texture off the card
 * or another context uses it)? ATI's Windows 98 driver leaves holes, bricks of 64 texels: YouTube's glow in Chromium.
 * Ways to make the texture: 0 NULL   1 zeros given with glTexImage2D   2 NULL, zeros with glTexSubImage2D   3 none, glCopyTexImage2D   4 NULL, drawn with once before the copy
 *   5 NULL, one texel given   6 as 0, glFinish after the copy   7 as 0, drawn with after the copy   8 as 1, glFinish after the copy   9 as 0, one texel given after the copy */
#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
static unsigned px[1024*512];
static void quad(void) { glEnable(GL_TEXTURE_2D); glBegin(GL_QUADS); glTexCoord2f(0,0); glVertex2f(.5f,.5f); glTexCoord2f(1,0); glVertex2f(.9f,.5f); glTexCoord2f(1,1); glVertex2f(.9f,.9f); glTexCoord2f(0,1); glVertex2f(.5f,.9f); glEnd(); glDisable(GL_TEXTURE_2D); }
int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR a, int sh)
{
    static const int S[][4] = { { 256,256,130,130 }, { 256,256,256,256 }, { 128,128,128,128 }, { 64,64,60,60 }, { 512,512,500,300 }, { 1024,512,700,500 }, { 256,128,200,100 } }; WNDCLASS q = {0}; PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 0, 32 }; HWND w; HDC d; int i, j, how, r; FILE *f = fopen(a,"w"); (void)hp; (void)sh; if (!f) return 1;
    p.cAlphaBits = 8; q.lpfnWndProc = DefWindowProc; q.hInstance = hi; q.lpszClassName = "GLBACK"; q.style = CS_OWNDC; RegisterClass(&q); w = CreateWindowEx(WS_EX_TOPMOST,"GLBACK","",WS_POPUP|WS_VISIBLE,20,20,1024,768,0,0,hi,0); d = GetDC(w); SetPixelFormat(d,ChoosePixelFormat(d,&p),&p); wglMakeCurrent(d,wglCreateContext(d)); fprintf(f,"%s\n",glGetString(GL_RENDERER)); glDisable(GL_DITHER);
    for (how = 0; how < 10; how++) { fprintf(f,"way %d:",how); for (i = 0; i < 7; i++) { int W = S[i][0], H = S[i][1], x = S[i][2], y = S[i][3], bad = 0; for (r = 0; r < 3; r++) { GLuint t; unsigned c = 0xFF000040 + r*0x30, one = 0; int b = 0;
            glClearColor((c&255)/255.f,0,0,1); glClear(GL_COLOR_BUFFER_BIT); glGenTextures(1,&t); glBindTexture(GL_TEXTURE_2D,t); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); ZeroMemory(px,sizeof px);
            if (how != 3) glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,W,H,0,GL_RGBA,GL_UNSIGNED_BYTE,how == 1 || how == 8 ? px : NULL); if (how == 2) glTexSubImage2D(GL_TEXTURE_2D,0,0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,px); if (how == 5) glTexSubImage2D(GL_TEXTURE_2D,0,W-1,H-1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&one); if (how == 4) quad();
            if (how == 3) glCopyTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,0,0,W,H,0); else glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,x,y);
            if (how == 6 || how == 8) glFinish(); if (how == 7) quad(); if (how == 9) glTexSubImage2D(GL_TEXTURE_2D,0,W-1,H-1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&one);
            glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,px); for (j = 0; j < W*H; j++) if (j%W < x-1 && j/W < y-1 && px[j] != c) b++; if (b > bad) bad = b; glDeleteTextures(1,&t); }
        fprintf(f," %dx%d(%dx%d) %d%%",W,H,x,y,(int)(bad*100.0/((x-1)*(y-1))+.999)); } fprintf(f,"\n"); fflush(f); SwapBuffers(d); }
    fprintf(f,"END\n"); fclose(f); return 0;
}
