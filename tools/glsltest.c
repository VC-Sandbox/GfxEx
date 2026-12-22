/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * glsltest <opengl layer dll> [out.txt] [seconds [width height [sprite size [bits per pixel: full-screen mode]]]] - the GLSL programs of cocos2d-x 2.x games through the layer (ogl_glsl.c), the way the engine
 * uses them (attributes 0..2, a matrix uniform, buffers): each result read back. With [seconds]: speed, a level-like load.
 * GFXEX_GL20=1, or 2 on a driver that has GLSL itself; 0 there: the driver's own GLSL, to check the expectations.
 * -DREAL_SHADERS=\"file\" compiles in the engine's original sources instead of the equivalents below.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 320
#define H 240
typedef unsigned int U; static HMODULE m; static FILE *o; static int fails, checks; static PROC(WINAPI *gpa)(LPCSTR);
static void *G(const char *n) { void *p = (void *)GetProcAddress(m, n); if (!p) p = (void *)gpa(n); if (!p) { fprintf(o, "missing %s\n", n); fails++; } return p; }
#define LIST F(void, glGetIntegerv, (U, int *)) F(void, glDeleteProgram, (U)) F(void, glTexSubImage2D, (U, int, int, int, int, int, U, U, const void *)) F(void, glClear, (U)) F(void, glClearColor, (float, float, float, float)) F(void, glEnable, (U)) F(void, glDisable, (U)) F(void, glBlendFunc, (U, U)) F(void, glBindTexture, (U, U)) F(void, glGenTextures, (int, U *)) F(void, glTexImage2D, (U, int, int, int, int, int, U, U, const void *)) \
 F(void, glTexParameteri, (U, U, int)) F(void, glViewport, (int, int, int, int)) F(void, glReadPixels, (int, int, int, int, U, U, void *)) F(U, glGetError, (void)) F(void, glDrawArrays, (U, int, int)) F(void, glDrawElements, (U, int, U, const void *)) F(const char *, glGetString, (U)) F(void, glFinish, (void)) F(void, glPixelStorei, (U, int)) \
 F(U, glCreateShader, (U)) F(void, glShaderSource, (U, int, const char *const *, const int *)) F(void, glCompileShader, (U)) F(void, glGetShaderiv, (U, U, int *)) F(U, glCreateProgram, (void)) F(void, glAttachShader, (U, U)) F(void, glBindAttribLocation, (U, U, const char *)) F(void, glLinkProgram, (U)) F(void, glGetProgramiv, (U, U, int *)) F(void, glUseProgram, (U)) \
 F(int, glGetUniformLocation, (U, const char *)) F(void, glUniformMatrix4fv, (int, int, BYTE, const float *)) F(void, glUniform4f, (int, float, float, float, float)) F(void, glUniform1f, (int, float)) F(void, glUniform1i, (int, int)) F(void, glEnableVertexAttribArray, (U)) F(void, glDisableVertexAttribArray, (U)) F(void, glVertexAttribPointer, (U, int, U, BYTE, int, const void *)) \
 F(void, glGenBuffers, (int, U *)) F(void, glBindBuffer, (U, U)) F(void, glBufferData, (U, int, const void *, U)) F(void, glDeleteShader, (U)) F(void, glActiveTexture, (U)) F(void, glBufferSubData, (U, int, int, const void *))
#define F(ret, name, args) typedef ret (WINAPI *T_##name) args; static T_##name name;
LIST
#undef F
#ifdef REAL_SHADERS
#include REAL_SHADERS
#else
#define VS(decl, body) "attribute vec4 a_position;\nattribute vec2 a_texCoord; // coordinates\nattribute vec4 a_color;\n#ifdef GL_ES\nvarying lowp vec4 v_fragmentColor;\nvarying mediump vec2 v_texCoord;\n#else\nvarying vec4 v_fragmentColor;\nvarying vec2 v_texCoord;\n#endif\n" decl "\nvoid main()\n{\n  gl_Position = CC_MVPMatrix * a_position;\n" body "}\n"
#define FS(decl, body) "#ifdef GL_ES\nprecision lowp float;\n#endif\n/* fragment */\nvarying vec4 v_fragmentColor;\nvarying vec2 v_texCoord;\nuniform sampler2D CC_Texture0;\n" decl "\nvoid main()\n{\n" body "}\n"
static const char *const SRC[8][2] = {
    { VS("", "  v_fragmentColor = a_color;\n"), FS("", "  gl_FragColor = v_fragmentColor;\n") },
    { VS("", "  v_texCoord = a_texCoord;\n"), FS("", "  gl_FragColor =  texture2D(CC_Texture0, v_texCoord);\n") },
    { VS("", "  v_fragmentColor = a_color;\n  v_texCoord = a_texCoord;\n"), FS("", "  gl_FragColor = v_fragmentColor * texture2D(CC_Texture0, v_texCoord);\n") },
    { VS("", "  v_fragmentColor = a_color;\n  v_texCoord = a_texCoord;\n"), FS("uniform float CC_alpha_value;", "  vec4 texColor = texture2D(CC_Texture0, v_texCoord);\n  // cut off\n  if ( texColor.a <= CC_alpha_value )\n    discard;\n  gl_FragColor = texColor * v_fragmentColor;\n") },
    { VS("", "  v_fragmentColor = a_color;\n  v_texCoord = a_texCoord;\n"), FS("", "  gl_FragColor = vec4( v_fragmentColor.rgb, // colour\n    v_fragmentColor.a * texture2D(CC_Texture0, v_texCoord).a );\n") },
    { VS("", "  v_texCoord = a_texCoord;\n"), FS("uniform vec4 u_color;", "  gl_FragColor =  texture2D(CC_Texture0, v_texCoord) * u_color;\n") },
    { VS("uniform vec4 u_color;\nuniform float u_pointSize;", "  gl_PointSize = u_pointSize;\n  v_fragmentColor = u_color;\n"), FS("", "  gl_FragColor = v_fragmentColor;\n") },
    { VS("", "  v_fragmentColor = vec4(a_color.rgb * a_color.a, a_color.a);\n  v_texCoord = a_texCoord;\n"), FS("", "  // gl_FragColor = smooth version;\n  gl_FragColor = v_fragmentColor * step(0.0, 1.0 - length(v_texCoord));\n") } };
#endif
#ifndef TEXNAME7
#define TEXNAME7 "a_texCoord"
#endif
static const char *const NAME[8] = { "colour", "texture", "colour x texture", "with alpha limit", "alpha texture x colour", "texture x uniform", "uniform colour", "round dots" };
static const char PRE[] = "uniform mat4 CC_PMatrix;\nuniform mat4 CC_MVMatrix;\nuniform mat4 CC_MVPMatrix;\nuniform vec4 CC_Time;\nuniform vec4 CC_SinTime;\nuniform vec4 CC_CosTime;\nuniform vec4 CC_Random01;\n//CC INCLUDES END\n\n";
static U prog[8]; static int mvp[8];
typedef struct { float x, y, z; BYTE c[4]; float u, v; } VT;
static void want(const char *n, const char *what, int x, int y, U rgb)
{
    BYTE p[4] = { 0 }; int i, ok = 1; glFinish(); glReadPixels(x, y, 1, 1, 0x1908, 0x1401, p); glReadPixels(x, y, 1, 1, 0x1908, 0x1401, p);      /* ATI's Windows 98 driver: the first read after drawing can give the picture before */ checks++; for (i = 0; i < 3; i++) if (abs(p[i] - (int)(rgb >> (16 - 8 * i) & 255)) > 6) ok = 0;
    if (!ok) fails++;
    fprintf(o, "%s %-24s %-26s %02x%02x%02x want %06x\n", ok ? "PASS" : "FAIL", n, what, p[0], p[1], p[2], rgb);
}
static void use(int k, float w, float h) { float a[16] = { 0 }; a[0] = 2 / w; a[5] = 2 / h; a[10] = -1; a[12] = a[13] = -1; a[15] = 1; glUseProgram(prog[k]); glUniformMatrix4fv(mvp[k], 1, 0, a); }
static void quadv(VT *q, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, U c) { int i; for (i = 0; i < 4; i++) { q[i].x = i & 1 ? x1 : x0; q[i].y = i & 2 ? y1 : y0; q[i].z = 0; q[i].u = i & 1 ? u1 : u0; q[i].v = i & 2 ? v1 : v0; q[i].c[0] = c >> 24; q[i].c[1] = c >> 16; q[i].c[2] = c >> 8; q[i].c[3] = c; } }
static void arrays(const char *b) { glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2); glVertexAttribPointer(0, 3, 0x1406, 0, sizeof(VT), b); glVertexAttribPointer(1, 4, 0x1401, 1, sizeof(VT), b + 12); glVertexAttribPointer(2, 2, 0x1406, 0, sizeof(VT), b + 16); }
static void draw(U c, float u1, float v1) { VT q[4]; quadv(q, 0, 0, W, H, 0, 0, u1, v1, c); arrays((const char *)q); glDrawArrays(5, 0, 4); }
static U tex(int w, int h, int alpha)
{
    U t; int x, y; BYTE *b = malloc(w * h * 4); for (y = 0; y < h; y++) for (x = 0; x < w; x++) { if (alpha) b[y * w + x] = x < w / 2 ? 255 : 64; else { BYTE *q = b + 4 * (y * w + x); q[0] = x < w / 2 ? 255 : 0; q[1] = y < h / 2 ? 255 : 0; q[2] = 255; q[3] = x < w / 2 ? 255 : 51; } }
    glGenTextures(1, &t); glBindTexture(0x0DE1, t); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600); glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F);
    glPixelStorei(0x0CF5, 1); glTexImage2D(0x0DE1, 0, alpha ? 0x1906 : 0x1908, w, h, 0, alpha ? 0x1906 : 0x1908, 0x1401, b); free(b); return t;
}
int main(int c, char **v)
{
    PIXELFORMATDESCRIPTOR d; HWND w; HDC dc; HGLRC rc; int k, i, round = 0, sec = c > 3 ? atoi(v[3]) : 0, sw = sec ? GetSystemMetrics(0) : W, sh = sec ? GetSystemMetrics(1) : H, sz = 60; U t1, t2, tn, vb[2]; const char *vs;
    HGLRC(WINAPI *cc)(HDC); BOOL(WINAPI *mc)(HDC, HGLRC); int(WINAPI *cp)(HDC, const PIXELFORMATDESCRIPTOR *); BOOL(WINAPI *sp)(HDC, int, const PIXELFORMATDESCRIPTOR *);
    if (sec && c > 5) { sw = atoi(v[4]); sh = atoi(v[5]); } if (sec && c > 6) sz = atoi(v[6]);
    if (sec && c > 7) { DEVMODEA dm; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm; dm.dmPelsWidth = sw; dm.dmPelsHeight = sh; dm.dmBitsPerPel = atoi(v[7]); dm.dmFields = 0x40000 | 0x80000 | 0x100000; if (ChangeDisplaySettingsA(&dm, 4)) sz = 1; }      /* a real full-screen mode; Windows restores the desktop's at the end */
    o = fopen(c > 2 ? v[2] : "glsltest.txt", "w"); m = LoadLibraryA(c > 1 ? v[1] : "gfxogl.dll"); if (!o || !m) return 2;
    gpa = (void *)GetProcAddress(m, "wglGetProcAddress"); cc = (void *)GetProcAddress(m, "wglCreateContext"); mc = (void *)GetProcAddress(m, "wglMakeCurrent"); cp = (void *)GetProcAddress(m, "wglChoosePixelFormat"); sp = (void *)GetProcAddress(m, "wglSetPixelFormat");
    w = CreateWindowA("STATIC", "glsltest", WS_POPUP | WS_VISIBLE, 0, 0, sw, sh, 0, 0, 0, 0); dc = GetDC(w); memset(&d, 0, sizeof d); d.nSize = sizeof d; d.nVersion = 1; d.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; d.cColorBits = 32; d.cAlphaBits = 8; d.cDepthBits = 24; d.cStencilBits = 8;
    sp(dc, cp(dc, &d), &d); rc = cc(dc); if (!rc || !mc(dc, rc)) { fprintf(o, "no context\n"); return 3; }
#define F(ret, name, args) name = (T_##name)G(#name);
    LIST
#undef F
    vs = glGetString ? glGetString(0x1F02) : NULL; fprintf(o, "%s, version %s\n", glGetString(0x1F01), vs); if (fails || atof(vs) < 2) { fprintf(o, "done, no OpenGL 2.0 (%d missing)\n", fails); return 1; }
    if (!sec) for (k = 0; k < 300; k++) {      /* deleted after the link, as the engine does: the names must come free */
        U s[2], p; int j, ok = 0; const char *t; p = glCreateProgram(); for (j = 0; j < 2; j++) { t = SRC[0][j]; s[j] = glCreateShader(j ? 0x8B30 : 0x8B31); { const char *q[2] = { PRE, t }; if (s[j]) glShaderSource(s[j], 2, q, NULL); } if (s[j]) { glCompileShader(s[j]); glAttachShader(p, s[j]); } }
        if (s[0] && s[1]) { glLinkProgram(p); glGetProgramiv(p, 0x8B82, &ok); } glDeleteShader(s[0]); glDeleteShader(s[1]); glDeleteProgram(p); if (!p || !ok) { fails++; fprintf(o, "FAIL program made and deleted, number %d\n", k); break; }
    }
    checks++;
again:
    for (k = 0; k < 8; k++) {
        U s[2]; int ok, j; prog[k] = glCreateProgram();
        for (j = 0; j < 2; j++) { const char *p[3] = { "", PRE, SRC[k][j] }; s[j] = glCreateShader(j ? 0x8B30 : 0x8B31); glShaderSource(s[j], 3, p, NULL); glCompileShader(s[j]); glGetShaderiv(s[j], 0x8B81, &ok); if (!ok) { fails++; fprintf(o, "FAIL compile %s %d\n", NAME[k], j); } glAttachShader(prog[k], s[j]); }
        glBindAttribLocation(prog[k], 0, "a_position"); glBindAttribLocation(prog[k], 1, "a_color"); glBindAttribLocation(prog[k], 2, k == 7 ? TEXNAME7 : "a_texCoord"); glLinkProgram(prog[k]); glDeleteShader(s[0]); glDeleteShader(s[1]); glGetProgramiv(prog[k], 0x8B82, &ok); if (!ok) { fails++; fprintf(o, "FAIL link %s\n", NAME[k]); }
        mvp[k] = glGetUniformLocation(prog[k], "CC_MVPMatrix"); glUseProgram(prog[k]); glUniform1i(glGetUniformLocation(prog[k], "CC_Texture0"), 0);
    }
    glViewport(0, 0, sw, sh); glActiveTexture(0x84C0); glClearColor(0, 0, 0, 0); t1 = tex(64, 64, 0); tn = tex(100, 60, 0); t2 = tex(64, 64, 1); glGenBuffers(2, vb);
    if (!sec) for (i = 0; i < 2; i++) {      /* twice, in this order: every program after every state */
        glClear(0x4000); glDisable(0x0BE2); glBindTexture(0x0DE1, t1); use(0, W, H); draw(0x80402010, 1, 1); want(NAME[0], "", 50, 50, 0x804020);
        use(1, W, H); draw(0x01020304, 1, 1); want(NAME[1], "lower left", 50, 50, 0xFFFFFF); want(NAME[1], "upper right", 250, 200, 0x0000FF);
        glBindTexture(0x0DE1, tn); draw(0, 1, 1); want(NAME[1], "100x60 lower left", 150, 50, 0xFFFFFF); want(NAME[1], "100x60 right of the middle", 170, 50, 0x00FFFF); want(NAME[1], "100x60 upper edge", 5, 238, 0xFF00FF); want(NAME[1], "100x60 right edge", 318, 238, 0x0000FF);
        glBindTexture(0x0DE1, t1); use(2, W, H); draw(0x80FF4080, 1, 1); want(NAME[2], "lower left", 50, 50, 0x80FF40); glEnable(0x0BE2); glBlendFunc(0x0302, 0x0303); glClear(0x4000); draw(0xFFFFFF80, 1, 1); want(NAME[2], "blended, half", 50, 50, 0x808080); want(NAME[2], "blended, 0.2 x half", 250, 50, 0x001A1A); glDisable(0x0BE2);
        glClear(0x4000); use(3, W, H); glUniform1f(glGetUniformLocation(prog[3], "CC_alpha_value"), 0.5f); draw(0xFFFFFFFF, 1, 1); want(NAME[3], "kept", 50, 50, 0xFFFFFF); want(NAME[3], "cut off", 250, 50, 0x000000); glClear(0x4000); draw(0xFFFFFF60, 1, 1); want(NAME[3], "kept, vertex alpha 0x60", 50, 50, 0xFFFFFF); want(NAME[3], "cut off, vertex alpha 0x60", 250, 50, 0x000000);
        {   static const unsigned short ix[12] = { 0, 1, 2, 3, 2, 1, 4, 5, 6, 7, 6, 5 }; VT q[8]; int j, bl;
            static const struct { const char *n; U a, b; int off, cnt; U k, c; } T[] = { { "offset 6, alpha 0/255", 0xFFFFFF00, 0xFFFFFFFF, 6, 6, 0xFFFFFF, 0 }, { "offset 6, alpha 255/60", 0xFFFFFFFF, 0xFFFFFF60, 6, 6, 0xFFFFFF, 0 }, { "one draw, alpha 0/255", 0xFFFFFF00, 0xFFFFFFFF, 0, 12, 0xFFFFFF, 0 }, { "one draw, alpha 255/0", 0xFFFFFFFF, 0xFFFFFF00, 0, 12, 0xFFFFFF, 0 } };
            for (j = 0; j < 4; j++) for (bl = 0; bl < 2; bl++) {
                quadv(q, 0, 0, 0, 0, 0, 0, 1, 1, T[j].a); quadv(q + 4, 0, 0, W, H, 0, 0, 1, 1, T[j].b); glClear(0x4000); if (bl) { glBindBuffer(0x8892, vb[0]); glBufferData(0x8892, sizeof q, q, 0x88E8); arrays(NULL); glBindBuffer(0x8892, 0); glBindBuffer(0x8893, vb[1]); glBufferData(0x8893, sizeof ix, ix, 0x88E4); glDrawElements(4, T[j].cnt, 0x1403, (const void *)(ULONG_PTR)(T[j].off * 2)); glBindBuffer(0x8893, 0); }
                else { arrays((const char *)q); glDrawElements(4, T[j].cnt, 0x1403, ix + T[j].off); } fprintf(o, "%s ", bl ? "vbo" : "mem"); want(T[j].n, "kept", 50, 50, T[j].k); fprintf(o, "    "); want(T[j].n, "cut off", 250, 50, T[j].c); }
            glClear(0x4000); draw(0xFFFFFF00, 1, 1); want("vertex alpha 0", "kept", 50, 50, 0xFFFFFF); want("vertex alpha 0", "cut off", 250, 50, 0);
            /* blended: limit from the first drawn vertex */
            glEnable(0x0BE2); glBlendFunc(1, 0); for (j = 0; j < 2; j++) { quadv(q, 0, 0, 0, 0, 0, 0, 1, 1, T[j].a); quadv(q + 4, 0, 0, W, H, 0, 0, 1, 1, T[j].b); arrays((const char *)q); for (bl = 0; bl < 2; bl++) { glClear(0x4000); if (bl) { glBindBuffer(0x8893, vb[1]); glDrawElements(4, 6, 0x1403, (const void *)12); glBindBuffer(0x8893, 0); } else glDrawElements(4, 6, 0x1403, ix + 6); want("blended offset 6", "kept", 50, 50, 0xFFFFFF); want("blended offset 6", "cut off", 250, 50, 0); } }
            glBlendFunc(0x0302, 0x0303);
            {   void (WINAPI *sf)(U, int, U) = (void *)GetProcAddress(m, "glStencilFunc"); void (WINAPI *so)(U, U, U) = (void *)GetProcAddress(m, "glStencilOp");     /* as a clipping node: stencil by the sprites, then the content */
                static const U CA[3][2] = { { 0xFFFFFF00, 0xFFFFFF00 }, { 0xFFFFFF00, 0xFFFFFFFF }, { 0xFFFFFFFF, 0xFFFFFF60 } };
                for (j = 0; j < 3; j++) { glClear(0x4400); glEnable(0x0B90); sf(0x0200, 1, 1); so(0x1E01, 0x1E00, 0x1E00); quadv(q, 0, 0, 0, 0, 0, 0, 1, 1, CA[j][0]); quadv(q + 4, 0, 0, W, H, 0, 0, 1, 1, CA[j][1]); arrays((const char *)q); use(3, W, H); glDrawElements(4, 12, 0x1403, ix);
                    sf(0x0202, 1, 1); so(0x1E00, 0x1E00, 0x1E00); use(0, W, H); draw(0xFF8040FF, 1, 1); glDisable(0x0B90); want("stencil by sprites", "content inside", 50, 50, 0xFF8040); want("stencil by sprites", "content outside", 250, 50, 0); } }
            glDisable(0x0BE2); }
        glEnable(0x0BE2); glClear(0x4000); glBindTexture(0x0DE1, t2); use(4, W, H); draw(0xFF8040FF, 1, 1); want(NAME[4], "full", 50, 50, 0xFF8040); want(NAME[4], "a quarter", 250, 50, 0x402010); glDisable(0x0BE2);
        glClear(0x4000); glBindTexture(0x0DE1, t1); use(5, W, H); glUniform4f(glGetUniformLocation(prog[5], "u_color"), 0.5f, 1, 0.25f, 1); draw(0x12345678, 1, 1); want(NAME[5], "", 50, 50, 0x80FF40);
        use(6, W, H); glUniform4f(glGetUniformLocation(prog[6], "u_color"), 1, 0.5f, 0, 1); draw(0x12345678, 1, 1); want(NAME[6], "", 50, 50, 0xFF8000);
        glClear(0x4000); use(7, W, H); { VT q[4]; quadv(q, 0, 0, 200, 200, -1, -1, 1, 1, 0xFF804080); arrays((const char *)q); glDrawArrays(5, 0, 4); } want(NAME[7], "centre, x alpha", 100, 100, 0x804020); want(NAME[7], "near the rim", 100, 5, 0x804020); want(NAME[7], "corner is empty", 8, 8, 0x000000);
        checks++; k = 0; glGetIntegerv(0x8069, &k); if (k != (int)t1) { fails++; fprintf(o, "FAIL texture bound after the dots: %d want %u\n", k, t1); }
        glBindTexture(0x0DE1, t1); use(2, W, H); draw(0xFFFFFFFF, 1, 1); want(NAME[2], "after the dots", 50, 50, 0xFFFFFF);
        {   VT q[8]; static const unsigned short ix[12] = { 0, 1, 2, 3, 2, 1, 4, 5, 6, 7, 6, 5 }; quadv(q, 0, 0, 100, 100, 0, 0, 0.4f, 0.4f, 0xFF0000FF); quadv(q + 4, 200, 100, 300, 200, 0, 0, 0.4f, 0.4f, 0x00FF00FF); glClear(0x4000);
            glBindBuffer(0x8892, vb[0]); glBufferData(0x8892, sizeof q, q, 0x88E8); arrays(NULL); glBindBuffer(0x8892, 0); glBindBuffer(0x8893, vb[1]); glBufferData(0x8893, sizeof ix, ix, 0x88E4); glDrawElements(4, 12, 0x1403, NULL); glBindBuffer(0x8893, 0);
            want("buffers, two sprites", "first", 50, 50, 0xFF0000); want("buffers, two sprites", "second", 250, 150, 0x00FF00); want("buffers, two sprites", "between", 150, 50, 0x000000); }
        k = glGetError(); checks++; if (k) { fails++; fprintf(o, "FAIL glGetError %04x\n", k); }
    }
    else {      /* a level: full-screen background (2 layers), ground, 40 batches of 50 sprites of 60x60, additive glow */
        static VT q[2000 * 4]; static unsigned short ix[12000]; int n, L; for (n = 0; n < 2000; n++) { static const int s[6] = { 0, 1, 2, 3, 2, 1 }; for (i = 0; i < 6; i++) ix[n * 6 + i] = n * 4 + s[i]; }
        glEnable(0x0BE2); glBlendFunc(1, 0x0303); glBindTexture(0x0DE1, t1); glBindBuffer(0x8893, vb[1]); glBufferData(0x8893, sizeof ix, ix, 0x88E4); glBindBuffer(0x8893, 0);
        for (L = 1; L <= 4; L++) { LARGE_INTEGER f, a, b; int fr = 0, sprites = 500 * L; MSG g; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
            do { int j; VT bg[4]; use(2, (float)sw, (float)sh); glClear(0x4000); for (j = 0; j < 2; j++) { quadv(bg, 0, 0, (float)sw, (float)sh, 0, 0, 1, 1, 0x8080FF80); arrays((const char *)bg); glDrawArrays(5, 0, 4); }
                for (n = 0; n < sprites; n++) { float x = (float)((n * 97 + fr * 7) % sw), y = (float)((n * 53) % sh); quadv(q + 4 * n, x, y, x + sz, y + sz, 0, 0, 1, 1, 0xFFFFFF80); }
                glBindBuffer(0x8892, vb[0]); glBufferData(0x8892, sprites * 4 * sizeof(VT), q, 0x88E8); arrays(NULL); glBindBuffer(0x8893, vb[1]); for (j = 0; j < 10 * L; j++) glDrawElements(4, 50 * 6, 0x1403, (const void *)(ULONG_PTR)(j * 50 * 6 * 2)); glBindBuffer(0x8893, 0); glBindBuffer(0x8892, 0);
                SwapBuffers(dc); fr++; while (PeekMessageA(&g, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&g); QueryPerformanceCounter(&b);
            } while ((double)(b.QuadPart - a.QuadPart) / f.QuadPart < sec);
            glFinish(); QueryPerformanceCounter(&b); fprintf(o, "%dx%d, 2 backgrounds + %d sprites of %dx%d: %.1f frames per second\n", sw, sh, sprites, sz, sz, fr / ((double)(b.QuadPart - a.QuadPart) / f.QuadPart)); fflush(o); }
    }
    if (!sec && round < 2) {      /* the same in a new context: a game that changes to full screen deletes the old one first; then the other order */
        BOOL(WINAPI *dcx)(HGLRC) = (void *)GetProcAddress(m, "wglDeleteContext"); HGLRC n; round++; if (round == 1) { mc(NULL, NULL); dcx(rc); rc = cc(dc); i = rc && mc(dc, rc); } else { n = cc(dc); i = n && mc(dc, n); dcx(rc); rc = n; }
        if (i) { fprintf(o, "new context, %s\n", round == 1 ? "old one deleted before" : "old one deleted after"); goto again; } fails++; fprintf(o, "FAIL no new context\n"); }
    {   BOOL(WINAPI *dl)(HGLRC) = (void *)GetProcAddress(m, "wglDeleteContext"); mc(NULL, NULL); dl(rc); ReleaseDC(w, dc); DestroyWindow(w); }      /* not left to the driver's process detach */
    fprintf(o, "done, %d of %d failed\n", fails, checks); fclose(o); if (sec && c > 7) ChangeDisplaySettingsA(NULL, 0); return fails;
}
