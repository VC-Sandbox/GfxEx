/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * ogl_fbo.c - framebuffer objects and non-power-of-two textures for drivers that have neither (ATI's Windows 9x driver,
 * OpenGL 1.3). Part of gfxogl.c.
 *
 * Framebuffer objects: everything is drawn into the window's back buffer. When the program leaves a framebuffer it drew
 * into, the drawn part is copied into the attached texture (glCopyTexSubImage2D, on the card); when it comes back without
 * clearing first, the texture is drawn into the back buffer again. The window's own picture is kept the same way only where
 * programs draw to the window, then to a framebuffer, then to the window again (g_win_keep). Limits: a framebuffer cannot
 * be larger than the window; depth and stencil are the window's and are lost at a change; one colour texture (2D, level 0).
 * Used only by programs that stop without framebuffer objects (fbo_mode).
 * Direct way (dir_*): Minecraft 1.13 / 1.14 draws the whole picture into one framebuffer as large as the window and then that texture over the whole
 * window. The picture is in the back buffer already, so that last draw is left out and nothing is copied. The copy is made after all when
 * the program does anything else with the texture or the window. This needs a back buffer that keeps its picture at SwapBuffers; that is measured.
 *
 * Non-power-of-two textures: the driver refuses them. The texture is made in the next power-of-two size and the texture
 * coordinates are scaled by the texture matrix around each draw that uses it. Repeat wrapping does not work for these.
 */
#define FB_MAX 64
#define TX_MAX 16384
#define UNITS 2
#define GLT_TEXTURE_2D 0x0DE1
typedef void (WINAPI *P_V)(void); typedef void (WINAPI *P_U)(GLenum); typedef void (WINAPI *P_UU)(GLenum, unsigned);
typedef void (WINAPI *P_IV)(GLenum, int *); typedef void (WINAPI *P_BV)(GLenum, GLubyte *); typedef void (WINAPI *P_FV)(GLenum, float *);
typedef void (WINAPI *P_TI2)(GLenum, int, int, int, int, int, GLenum, GLenum, const void *);
typedef void (WINAPI *P_TS2)(GLenum, int, int, int, int, int, GLenum, GLenum, const void *);
typedef void (WINAPI *P_CTS)(GLenum, int, int, int, int, int, int, int);
typedef void (WINAPI *P_TPI)(GLenum, GLenum, int); typedef void (WINAPI *P_GEN)(int, unsigned *);
typedef void (WINAPI *P_DA)(GLenum, int, int); typedef void (WINAPI *P_DE)(GLenum, int, GLenum, const void *);
typedef void (WINAPI *P_F2)(float, float); typedef void (WINAPI *P_F3)(float, float, float); typedef void (WINAPI *P_F4)(float, float, float, float);
typedef void (WINAPI *P_LM)(const float *); typedef GLubyte (WINAPI *P_ISE)(GLenum);
#define GL0(n) (REAL(P_V, OGL_##n)())
#define GLU(n, a) (REAL(P_U, OGL_##n)(a))

static struct { unsigned short w, h, pw, ph; } g_tx[TX_MAX];     /* by texture name: w != 0 = padded, w x h inside pw x ph */
static struct { unsigned tex, depth; int used, valid, w, h, stale; } g_fb[FB_MAX];       /* by name; 0 = the window */
static unsigned g_cur_fb, g_unit, g_bound[8], g_rb_next = 1, g_aux; static int g_aux_w, g_aux_h, g_aux_pw, g_aux_ph;
static int g_held, g_hclr, g_shown, g_keep = -1; static float g_hcol[4];      /* direct way: the framebuffer whose picture only the back buffer has; a clear of the window put off; shown; SwapBuffers keeps the picture */
static int g_touched, g_restore, g_fbo = -1, g_npot = -1, g_win_keep, g_npot_any;

static int has_ext(const char *list, const char *name)
{
    int n = lstrlenA(name); const char *p = list;
    if (!p) return 0;
    while (*p) { const char *q = p; int k = 0; while (*q && *q != ' ') q++; if (q - p == n) { while (k < n && p[k] == name[k]) k++; if (k == n) return 1; } p = *q ? q + 1 : q; }
    return 0;
}
static const char *real_ext(void) { typedef const GLubyte *(WINAPI *T)(GLenum); return (const char *)REAL(T, OGL_glGetString)(GL_EXTENSIONS); }
/* LWJGL 3 opens its window with GLFW, before its own OpenGL library is loaded; the 32-bit files have a "32" in their names */
static int lwjgl3(void) { return GetModuleHandleA("glfw32.dll") || GetModuleHandleA("glfw.dll") || GetModuleHandleA("lwjgl_opengl32.dll") || GetModuleHandleA("lwjgl_opengl.dll"); }
/* 1 = this program gets framebuffer objects from the layer: the driver has none, and the program is one that stops without
 * them - Minecraft 1.13 / 1.14 (LWJGL 3) or a cocos2d-x game. Minecraft up to 1.12 (LWJGL 2) draws without and is faster so.
 * GFXEX_FBO=1 / 0 in the environment: always / never; 2: also on a driver that has them (for tests); 3: as 2, the window treated as for Minecraft */
static int fbo_mode(void)
{
    const char *e; char v[8] = ""; int force = -1;
    if (g_fbo >= 0) return g_fbo;
    e = real_ext(); if (!e) return 0;                            /* no context yet: ask again */
    if (GetEnvironmentVariableA("GFXEX_FBO", v, sizeof v)) force = v[0] - '0';
    g_win_keep = GetModuleHandleA("libcocos2d.dll") != NULL || force == 1 || force == 2;
    g_npot = force >= 2 || !has_ext(e, "GL_ARB_texture_non_power_of_two");
    if (force < 2 && (has_ext(e, "GL_EXT_framebuffer_object") || has_ext(e, "GL_ARB_framebuffer_object"))) g_fbo = 0;
    else g_fbo = force >= 0 ? force != 0 : lwjgl3() || GetModuleHandleA("libcocos2d.dll") != NULL;
    if (!g_fbo) g_npot = 0;                                      /* other programs: nothing changes */
    lprintf("framebuffer objects: %s%s\r\n", g_fbo ? "from this layer (drawn in the back buffer, then copied)" : "not provided", g_npot ? ", non-power-of-two textures padded" : "");
    return g_fbo;
}
static int pot(int n) { int p = 1; while (p < n) p <<= 1; return p; }

/* ---- coordinates of padded textures ---- */
static int scale_unit(unsigned u) { unsigned t = u < 8 ? g_bound[u] : 0; return t && t < TX_MAX && g_tx[t].w; }
static int g_scaled; static unsigned g_rb_bound; static float g_sm[UNITS][16]; static float *g_savem(unsigned u) { return g_sm[u]; }
static HDC wglGetCurrentDC_(void) { typedef HDC (WINAPI *T)(void); return REAL(T, OGL_wglGetCurrentDC)(); }
static P_U real_active(void) { static P_U f; typedef PROC (WINAPI *T)(LPCSTR); if (!f) f = (P_U)REAL(T, OGL_wglGetProcAddress)("glActiveTextureARB"); return f; }
static void coords_push(void)
{
    unsigned u; int mode; float m[16];
    if (!g_npot_any) return;
    for (u = 0; u < UNITS; u++) if (scale_unit(u)) {
        unsigned t = g_bound[u];
        if (u != g_unit && real_active()) real_active()(0x84C0 + u);
        REAL(P_IV, OGL_glGetIntegerv)(0x0BA0, &mode); GLU(glMatrixMode, 0x1702);
        REAL(P_FV, OGL_glGetFloatv)(0x0BA8, g_savem(u));
        {   float s = (float)g_tx[t].w / g_tx[t].pw, r = (float)g_tx[t].h / g_tx[t].ph, *o = g_savem(u); int i;      /* scale * the program's matrix */
            for (i = 0; i < 16; i++) m[i] = o[i];
            for (i = 0; i < 4; i++) { m[4 * i] *= s; m[4 * i + 1] *= r; }
            REAL(P_LM, OGL_glLoadMatrixf)(m); }
        GLU(glMatrixMode, mode); g_scaled |= 1 << u;
        if (u != g_unit && real_active()) real_active()(0x84C0 + g_unit);
    }
}
static void coords_pop(void)
{
    unsigned u; int mode;
    if (!g_scaled) return;
    for (u = 0; u < UNITS; u++) if (g_scaled & 1 << u) {
        if (u != g_unit && real_active()) real_active()(0x84C0 + u);
        REAL(P_IV, OGL_glGetIntegerv)(0x0BA0, &mode); GLU(glMatrixMode, 0x1702); REAL(P_LM, OGL_glLoadMatrixf)(g_savem(u)); GLU(glMatrixMode, mode);
        if (u != g_unit && real_active()) real_active()(0x84C0 + g_unit);
    }
    g_scaled = 0;
}

/* the program's pixel store settings out of the way for a transfer of the layer's own, and back */
static const GLenum PSTORE[8] = { 0x0D02, 0x0D03, 0x0D04, 0x0D05, 0x0CF2, 0x0CF3, 0x0CF4, 0x0CF5 };       /* pack, unpack: row length, skip rows, skip pixels, alignment */
static void store_set(const int *v) { typedef void (WINAPI *T)(GLenum, int); int i; for (i = 0; i < 8; i++) REAL(T, OGL_glPixelStorei)(PSTORE[i], v[i]); }
static void store_off(int *o) { static const int Z[8] = { 0, 0, 0, 1, 0, 0, 0, 1 }; int i; for (i = 0; i < 8; i++) { o[i] = Z[i]; REAL(P_IV, OGL_glGetIntegerv)(PSTORE[i], &o[i]); } store_set(Z); }

/* ---- the back buffer as a framebuffer ---- */
static void copy_to(unsigned tex, int w, int h)
{
    int old; REAL(P_IV, OGL_glGetIntegerv)(0x8069, &old);
    REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, tex);
    REAL(P_CTS, OGL_glCopyTexSubImage2D)(GLT_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
    if (tex < TX_MAX && g_tx[tex].w && w == g_tx[tex].w && h == g_tx[tex].h) {      /* its last column and row once more in the padding, for linear filtering */
        int x = g_tx[tex].pw > w, y = g_tx[tex].ph > h;
        if (x) REAL(P_CTS, OGL_glCopyTexSubImage2D)(GLT_TEXTURE_2D, 0, w, 0, w - 1, 0, 1, h);
        if (y) REAL(P_CTS, OGL_glCopyTexSubImage2D)(GLT_TEXTURE_2D, 0, 0, h, 0, h - 1, w, 1);
        if (x && y) REAL(P_CTS, OGL_glCopyTexSubImage2D)(GLT_TEXTURE_2D, 0, w, h, w - 1, h - 1, 1, 1);
    }
    REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, old);
}
static void fb_copy(int f) { copy_to(g_fb[f].tex, g_fb[f].w, g_fb[f].h); g_fb[f].valid = 1; g_fb[f].stale = 0; }

/* ---- the direct way ---- */
static int dir_mode(void)                       /* GFXEX_DIRECT=0 in the environment: never */
{
    static int m = -1; char v[8] = "";
    if (m < 0) { m = !(GetEnvironmentVariableA("GFXEX_DIRECT", v, sizeof v) && v[0] == '0'); lprintf("direct drawing: %s\r\n", m ? "when it fits" : "off"); }
    return m;
}
static int dir_fits(int f)
{
    RECT r; HWND w;
    if (g_win_keep || !g_keep || !f || !g_fb[f].tex || !dir_mode()) return 0;
    w = WindowFromDC(wglGetCurrentDC_());
    return w && GetClientRect(w, &r) && r.right == g_fb[f].w && r.bottom == g_fb[f].h;
}
/* the picture is needed as a texture, or the window gets one of its own: copy now, then the clear that was put off */
static void dir_flush(void)
{
    int f = g_held; if (!f) return;
    g_held = 0; if (g_fb[f].stale && g_fb[f].tex) fb_copy(f);
    if (g_hclr) {
        typedef void (WINAPI *T)(float, float, float, float); float o[4]; g_hclr = 0;
        REAL(P_FV, OGL_glGetFloatv)(0x0C22, o); REAL(T, OGL_glClearColor)(g_hcol[0], g_hcol[1], g_hcol[2], g_hcol[3]); GLU(glClear, 0x4000); REAL(T, OGL_glClearColor)(o[0], o[1], o[2], o[3]);
    }
}
/* does SwapBuffers keep the back buffer's picture? Eight pixels before and after; until three frames said yes the copy is made as well */
static DWORD g_spx[8]; static int g_smp, g_same;
static void dir_sample(DWORD *o)
{
    typedef void (WINAPI *T)(int, int, int, int, GLenum, GLenum, void *); int i, ps[8], w = g_fb[g_smp].w, h = g_fb[g_smp].h; DWORD d;
    store_off(ps); REAL(T, OGL_glReadPixels)(0, 0, 1, 1, 0x1908, 0x1401, &d);       /* ATI's Windows 98 driver: the first read can give the picture before */
    for (i = 0; i < 8; i++) { o[i] = 0; REAL(T, OGL_glReadPixels)((2 * i + 1) * w / 16, ((i * 5 + 3) % 8 * 2 + 1) * h / 16, 1, 1, 0x1908, 0x1401, &o[i]); o[i] &= 0xFFFFFF; }
    store_set(ps);
}
/* a plain picture shows nothing: while it is not known yet, the eight pixels get eight colours (the copy made before has the right ones) */
static void dir_mark(int f)
{
    typedef void (WINAPI *T4)(float, float, float, float); typedef void (WINAPI *TI)(int, int, int, int); int i, w = g_fb[f].w, h = g_fb[f].h;
    REAL(P_U, OGL_glPushAttrib)(0x000FFFFF); GLU(glEnable, 0x0C11);
    for (i = 0; i < 8; i++) { REAL(TI, OGL_glScissor)((2 * i + 1) * w / 16, ((i * 5 + 3) % 8 * 2 + 1) * h / 16, 1, 1); REAL(T4, OGL_glClearColor)((float)(i & 1), (float)(i >> 1 & 1), (float)(i >> 2 & 1), 1); GLU(glClear, 0x4000); }
    GL0(glPopAttrib);
}
static void dir_shown(int f)                    /* the picture is the window's now; SwapBuffers comes next */
{
    if (g_keep < 0) { { if (g_fb[f].stale) fb_copy(f); dir_mark(f); } g_smp = f; dir_sample(g_spx); } else g_smp = 0;
}
static int dir_kept(int f)                      /* back at framebuffer f: is its picture still in the back buffer? */
{
    DWORD n[8]; int i, j, eq = 1, k = 0;
    if (!g_smp) return g_keep > 0;
    if (g_smp != f) { g_smp = 0; return 0; }
    dir_sample(n); g_smp = 0;
    for (i = 0; i < 8; i++) { if (n[i] != g_spx[i]) eq = 0; for (j = 0; j < i && n[j] != n[i]; j++) ; if (j == i) k++; }
    if (!eq) {                                  /* one difference (another window in front, say) starts the count again; a driver that never keeps it ends it */
        static int miss; lprintf("direct drawing: the picture changed at SwapBuffers (%d), first at pixel %d: %06lx, was %06lx\r\n", miss + 1, (n[0] == g_spx[0]) + (n[0] == g_spx[0] && n[1] == g_spx[1]), n[0], g_spx[0]);
        g_same = 0; g_keep = ++miss >= 24 ? 0 : -1; if (!g_keep) lputs("direct drawing: off, back to copies\r\n");
        return 0;
    }
    if (g_keep < 0 && k >= 3 && ++g_same >= 3) { g_keep = 1; lputs("direct drawing: on, the back buffer keeps its picture\r\n"); }
    return g_keep > 0;
}
static int geti(GLenum p) { int v[4] = { 0 }; REAL(P_IV, OGL_glGetIntegerv)(p, v); return v[0]; }
/* is this draw nothing but the held framebuffer's texture over the whole window? */
static int dir_quad(GLenum m, int first, int n)
{
    typedef void (WINAPI *TP)(GLenum, void **); static const GLenum OFF[] = { 0x0BE2, 0x0BC0, 0x0B60, 0x0B50, 0x0C11, 0x0B71, 0x0B90, 0x0BF2 };      /* blend, alpha test, fog, lighting, scissor, depth test, stencil, logic op */
    P_ISE on = REAL(P_ISE, OGL_glIsEnabled); GLubyte cm[4]; int i, vp[4], t[4], env = 0, f = g_held, seen = 0, vs, ts, un = g_unit; float mv[16], pr[16], tm[16], c[4]; BYTE *v = NULL, *x = NULL, *q = NULL; void *e = NULL; const float *I;
    static const float ID[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (!f || g_cur_fb || (g_shown && !g_hclr) || m != 7 || n != 4 || first < 0 || g_bound[0] != g_fb[f].tex) return 0;
    for (i = 0; i < (int)(sizeof OFF / sizeof OFF[0]); i++) if (on(OFF[i])) return 0;
    if (geti(0x8896) || geti(0x889A) || !on(0x8074)) return 0;                         /* the arrays are the program's own memory */
    if (real_active()) { real_active()(0x84C1); i = on(GLT_TEXTURE_2D); real_active()(0x84C0); if (i || !on(GLT_TEXTURE_2D)) { real_active()(0x84C0 + un); return 0; } }
    { typedef void (WINAPI *T)(GLenum, GLenum, int *); REAL(T, OGL_glGetTexEnviv)(0x2300, 0x2200, &env); } REAL(P_FV, OGL_glGetFloatv)(0x0BA8, tm); if (real_active()) real_active()(0x84C0 + un);
    REAL(P_BV, OGL_glGetBooleanv)(0x0C23, cm); REAL(P_IV, OGL_glGetIntegerv)(0x0BA2, vp);
    if (!cm[0] || !cm[1] || !cm[2] || vp[0] || vp[1] || vp[2] != g_fb[f].w || vp[3] != g_fb[f].h || (env != 0x2100 && env != 0x1E01)) return 0;
    for (I = ID, i = 0; i < 16; i++) if (tm[i] != I[i]) return 0;
    if (geti(0x807A) != 3 || geti(0x807B) != 0x1406 || geti(0x8088) != 2 || geti(0x8089) != 0x1406) return 0;
    vs = geti(0x807C); ts = geti(0x808A); if (!vs) vs = 12; if (!ts) ts = 8;
    REAL(TP, OGL_glGetPointerv)(0x808E, &e); v = (BYTE *)e; REAL(TP, OGL_glGetPointerv)(0x8092, &e); x = (BYTE *)e; if (!v || !x) return 0;
    if (on(0x8076)) { i = geti(0x8083); if (geti(0x8081) < 3 || geti(0x8082) != 0x1401) return 0; if (!i) i = geti(0x8081); REAL(TP, OGL_glGetPointerv)(0x8090, &e); if (!(q = (BYTE *)e)) return 0; t[0] = i; }
    else { REAL(P_FV, OGL_glGetFloatv)(0x0B00, c); if (c[0] != 1 || c[1] != 1 || c[2] != 1) return 0; }
    REAL(P_FV, OGL_glGetFloatv)(0x0BA6, mv); REAL(P_FV, OGL_glGetFloatv)(0x0BA7, pr);
    for (i = first; i < first + 4; i++) {
        const float *a = (const float *)(v + i * vs), *b = (const float *)(x + i * ts); float w[4], k[4], X, Y; int j;
        for (j = 0; j < 4; j++) w[j] = mv[j] * a[0] + mv[4 + j] * a[1] + mv[8 + j] * a[2] + mv[12 + j];
        for (j = 0; j < 4; j++) k[j] = pr[j] * w[0] + pr[4 + j] * w[1] + pr[8 + j] * w[2] + pr[12 + j] * w[3];
        if (k[3] < .001f) return 0;
        X = (k[0] / k[3] + 1) / 2; Y = (k[1] / k[3] + 1) / 2;
        if (X - b[0] > .001f || b[0] - X > .001f || Y - b[1] > .001f || b[1] - Y > .001f) return 0;                /* texture and window agree at this corner */
        j = (X > .999f && X < 1.001f ? 1 : X > -.001f && X < .001f ? 0 : 8) | (Y > .999f && Y < 1.001f ? 2 : Y > -.001f && Y < .001f ? 0 : 8); if (j > 3) return 0; seen |= 1 << j;
        if (q && (q[i * t[0]] & q[i * t[0] + 1] & q[i * t[0] + 2]) != 255) return 0;
    }
    return seen == 15;
}
/* before a draw of vertex arrays: 1 = left out */
static int dir_draw(GLenum m, int first, int n, int glsl)
{
    static LONG k; int f = g_held;
    if (!f || g_cur_fb) return 0;
    if (!glsl && dir_quad(m, first, n)) { g_hclr = 0; g_shown = 1; dir_shown(f); return 1; }
    if (!g_shown && InterlockedIncrement(&k) <= 5) lprintf("direct drawing: other draw (mode %u, %d vertices, texture %u), copied\r\n", m, n, g_bound[0]);
    dir_flush(); return 0;
}
/* draw w x h of texture tex (pw x ph) into the lower left corner of the back buffer, every state put back */
static void draw_back(unsigned tex, int w, int h, int pw, int ph)
{
    float s = (float)w / pw, t = (float)h / ph; int mode, mf = 0x2600;
    REAL(P_U, OGL_glPushAttrib)(0x000FFFFF); REAL(P_IV, OGL_glGetIntegerv)(0x0BA0, &mode);
    if (real_active()) { real_active()(0x84C1); GLU(glDisable, GLT_TEXTURE_2D); real_active()(0x84C0); }
    GLU(glDisable, 0x0B71); GLU(glDisable, 0x0BE2); GLU(glDisable, 0x0BC0); GLU(glDisable, 0x0B50); GLU(glDisable, 0x0B60); GLU(glDisable, 0x0C11); GLU(glDisable, 0x0B44); GLU(glDisable, 0x0B90);
    {   typedef void (WINAPI *T)(GLubyte, GLubyte, GLubyte, GLubyte); REAL(T, OGL_glColorMask)(1, 1, 1, 1); }
    {   typedef void (WINAPI *T)(GLubyte); REAL(T, OGL_glDepthMask)(0); }
    {   typedef void (WINAPI *T)(int, int, int, int); REAL(T, OGL_glViewport)(0, 0, w, h); }
    {   typedef void (WINAPI *T)(GLenum, GLenum, int); REAL(T, OGL_glTexEnvi)(0x2300, 0x2200, 0x1E01); }
    GLU(glEnable, GLT_TEXTURE_2D); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, tex);
    {   typedef void (WINAPI *T)(GLenum, GLenum, int *); REAL(T, OGL_glGetTexParameteriv)(GLT_TEXTURE_2D, 0x2801, &mf); if (mf != 0x2600) REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2801, 0x2600); }      /* a mipmap filter without mipmaps would draw no texture */
    GLU(glMatrixMode, 0x1702); GL0(glPushMatrix); GL0(glLoadIdentity); GLU(glMatrixMode, 0x1701); GL0(glPushMatrix); GL0(glLoadIdentity); GLU(glMatrixMode, 0x1700); GL0(glPushMatrix); GL0(glLoadIdentity);
    GLU(glBegin, 7);
    REAL(P_F2, OGL_glTexCoord2f)(0, 0); REAL(P_F2, OGL_glVertex2f)(-1, -1); REAL(P_F2, OGL_glTexCoord2f)(s, 0); REAL(P_F2, OGL_glVertex2f)(1, -1);
    REAL(P_F2, OGL_glTexCoord2f)(s, t); REAL(P_F2, OGL_glVertex2f)(1, 1); REAL(P_F2, OGL_glTexCoord2f)(0, t); REAL(P_F2, OGL_glVertex2f)(-1, 1);
    GL0(glEnd); if (mf != 0x2600) REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2801, mf);
    GL0(glPopMatrix); GLU(glMatrixMode, 0x1701); GL0(glPopMatrix); GLU(glMatrixMode, 0x1702); GL0(glPopMatrix); GLU(glMatrixMode, mode);
    GL0(glPopAttrib);
}
static void fb_draws(int full_clear)            /* before anything that draws */
{
    if (g_fbo <= 0) return;
    if (g_held && !g_cur_fb) dir_flush();
    if (g_restore) {
        g_restore = 0;
        if (!full_clear) {
            if (g_cur_fb) { unsigned t = g_fb[g_cur_fb].tex; int pw = g_fb[g_cur_fb].w, ph = g_fb[g_cur_fb].h; if (t < TX_MAX && g_tx[t].w) { pw = g_tx[t].pw; ph = g_tx[t].ph; } draw_back(t, g_fb[g_cur_fb].w, g_fb[g_cur_fb].h, pw, ph); }
            else draw_back(g_aux, g_aux_w, g_aux_h, g_aux_pw, g_aux_ph);
        }
    }
    g_touched = 1;
}
static void fb_store(void)                      /* the back buffer holds g_cur_fb's picture: keep it */
{
    if (!g_touched) return;
    g_touched = 0;
    if (g_cur_fb) { if (g_fb[g_cur_fb].tex) fb_copy(g_cur_fb); }
    else if (g_win_keep) {
        RECT r; HWND w = WindowFromDC(wglGetCurrentDC_()); int cw, ch, old;
        if (!w || !GetClientRect(w, &r) || r.right <= 0 || r.bottom <= 0) return;
        cw = r.right; ch = r.bottom;
        if (!g_aux || cw != g_aux_w || ch != g_aux_h) {
            if (!g_aux) REAL(P_GEN, OGL_glGenTextures)(1, &g_aux);
            g_aux_w = cw; g_aux_h = ch; g_aux_pw = pot(cw); g_aux_ph = pot(ch);
            REAL(P_IV, OGL_glGetIntegerv)(0x8069, &old); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, g_aux);
            REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2801, 0x2600); REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2800, 0x2600);
            REAL(P_TI2, OGL_glTexImage2D)(GLT_TEXTURE_2D, 0, 0x8058, g_aux_pw, g_aux_ph, 0, 0x1908, 0x1401, NULL); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, old);
        }
        copy_to(g_aux, cw, ch); g_fb[0].valid = 1;
    }
}

/* ---- the entry points ---- */
static void WINAPI x_glGenFramebuffers(int n, unsigned *ids) { int i, k; for (i = 0; i < n; i++) { ids[i] = 0; for (k = 1; k < FB_MAX; k++) if (!g_fb[k].used) { ZeroMemory(&g_fb[k], sizeof g_fb[k]); g_fb[k].used = 1; ids[i] = k; break; } if (!ids[i]) lputs("glGenFramebuffers: no more names\r\n"); } }
static void WINAPI x_glBindFramebuffer(GLenum tgt, unsigned id)
{
    static LONG n; (void)tgt;
    if (id >= FB_MAX || id == g_cur_fb) return;
    if (InterlockedIncrement(&n) <= 12) lprintf("glBindFramebuffer %u (was %u%s)\r\n", id, g_cur_fb, g_touched ? ", drawn" : "");
    if (g_restore) g_restore = 0;                                /* left without drawing: what was kept stays right */
    if (g_held && id == (unsigned)g_held && !g_cur_fb) {          /* back at the framebuffer whose picture the back buffer has */
        int k = !g_shown || dir_kept(id); g_held = g_hclr = g_shown = 0; g_cur_fb = id;
        if (k) { g_touched = 1; g_restore = 0; } else { g_touched = 0; g_fb[id].stale = 0; g_restore = g_fb[id].valid; }
        return;
    }
    if (!id && g_touched && g_cur_fb && dir_fits(g_cur_fb)) { g_held = g_cur_fb; g_fb[g_held].stale = 1; g_hclr = g_shown = 0; g_touched = 0; g_cur_fb = 0; g_restore = 0; return; }
    dir_flush(); fb_store();
    g_cur_fb = id; if (id) g_fb[id].used = 1;
    g_restore = g_fb[id].valid && (id || g_win_keep);
    if (!id && g_restore) { fb_draws(0); g_touched = 0; }      /* the window's picture at once: SwapBuffers or a read may be next; it equals what is kept */
}
static void WINAPI x_glDeleteFramebuffers(int n, const unsigned *ids) { int i; dir_flush(); for (i = 0; i < n; i++) if (ids[i] && ids[i] < FB_MAX) { if (ids[i] == g_cur_fb) x_glBindFramebuffer(0, 0); g_fb[ids[i]].used = 0; g_fb[ids[i]].valid = 0; } }
static void fbo_detach(unsigned tex) { int i; if (g_held && g_fb[g_held].tex == tex) { g_fb[g_held].stale = 0; dir_flush(); } for (i = 1; i < FB_MAX; i++) if (g_fb[i].tex == tex) { g_fb[i].tex = 0; g_fb[i].valid = 0; if (i == (int)g_cur_fb) g_restore = 0; } }      /* this texture is deleted */
static GLubyte WINAPI x_glIsFramebuffer(unsigned id) { return id && id < FB_MAX && g_fb[id].used; }
static GLenum WINAPI x_glCheckFramebufferStatus(GLenum tgt)
{
    RECT r; HWND w = WindowFromDC(wglGetCurrentDC_()); int f = g_cur_fb; (void)tgt;
    if (!f) return 0x8CD5;
    if (!g_fb[f].tex) return 0x8CD7;
    if (w && GetClientRect(w, &r) && (g_fb[f].w > r.right || g_fb[f].h > r.bottom)) { lprintf("framebuffer %d: %dx%d is larger than the window (%ldx%ld)\r\n", f, g_fb[f].w, g_fb[f].h, r.right, r.bottom); return 0x8CDD; }
    return 0x8CD5;
}
static void WINAPI x_glFramebufferTexture2D(GLenum tgt, GLenum att, GLenum tt, unsigned tex, int level)
{
    int f = g_cur_fb, old, w = 0, h = 0; typedef void (WINAPI *T)(GLenum, int, GLenum, int *); (void)tgt; (void)tt;
    if (!f || att != 0x8CE0 || level) { lprintf("glFramebufferTexture2D: attachment %04x level %d not kept\r\n", att, level); return; }
    fb_store(); g_fb[f].tex = tex; g_fb[f].valid = 0; g_restore = 0;
    if (!tex) return;
    if (tex < TX_MAX && g_tx[tex].w) { w = g_tx[tex].w; h = g_tx[tex].h; }
    else { REAL(P_IV, OGL_glGetIntegerv)(0x8069, &old); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, tex); REAL(T, OGL_glGetTexLevelParameteriv)(GLT_TEXTURE_2D, 0, 0x1000, &w); REAL(T, OGL_glGetTexLevelParameteriv)(GLT_TEXTURE_2D, 0, 0x1001, &h); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, old); }
    g_fb[f].w = w; g_fb[f].h = h; g_fb[f].valid = g_restore = w > 0 && h > 0;      /* what the texture holds is the picture so far */
    lprintf("framebuffer %d: texture %u, %dx%d\r\n", f, tex, w, h);
}
static void WINAPI x_glFramebufferTexture1D(GLenum a, GLenum b, GLenum c, unsigned d, int e) { (void)a; (void)b; (void)c; (void)d; (void)e; lputs("glFramebufferTexture1D: not supported\r\n"); }
static void WINAPI x_glFramebufferTexture3D(GLenum a, GLenum b, GLenum c, unsigned d, int e, int f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; lputs("glFramebufferTexture3D: not supported\r\n"); }
static void WINAPI x_glFramebufferRenderbuffer(GLenum tgt, GLenum att, GLenum rt, unsigned rb) { (void)tgt; (void)att; (void)rt; if (g_cur_fb) g_fb[g_cur_fb].depth = rb; }      /* the window's depth and stencil serve */
static void WINAPI x_glGenRenderbuffers(int n, unsigned *ids) { int i; for (i = 0; i < n; i++) ids[i] = g_rb_next++; }
static void WINAPI x_glDeleteRenderbuffers(int n, const unsigned *ids) { (void)n; (void)ids; }
static void WINAPI x_glBindRenderbuffer(GLenum t, unsigned id) { (void)t; g_rb_bound = id; }
static GLubyte WINAPI x_glIsRenderbuffer(unsigned id) { return id && id < g_rb_next; }
static void WINAPI x_glRenderbufferStorage(GLenum t, GLenum f, int w, int h) { (void)t; (void)f; (void)w; (void)h; }
static void WINAPI x_glGetRenderbufferParameteriv(GLenum t, GLenum p, int *v) { (void)t; (void)p; *v = 0; }
static void WINAPI x_glGetFramebufferAttachmentParameteriv(GLenum t, GLenum a, GLenum p, int *v)
{
    int f = g_cur_fb; (void)t; *v = 0;
    if (p == 0x8CD0) *v = !f ? 0 : a == 0x8CE0 ? (g_fb[f].tex ? 0x1702 : 0) : g_fb[f].depth ? 0x8D41 : 0; else if (p == 0x8CD1 && f) *v = a == 0x8CE0 ? g_fb[f].tex : g_fb[f].depth;
}
static void WINAPI x_glGenerateMipmap(GLenum tgt)       /* SGIS_generate_mipmap makes them when level 0 is written: write it again */
{
    int t = 0; static LONG n;
    REAL(P_IV, OGL_glGetIntegerv)(0x8069, &t);
    if (t > 0 && t < TX_MAX && g_tx[t].w) { REAL(P_TPI, OGL_glTexParameteri)(tgt, 0x2801, 0x2601); return; }          /* padded: no mipmaps, linear */
    REAL(P_TPI, OGL_glTexParameteri)(tgt, 0x8191, 1);
    {   typedef void (WINAPI *TL)(GLenum, int, GLenum, int *); typedef void (WINAPI *TG)(GLenum, int, GLenum, GLenum, void *); int w = 0, h = 0, ps[8]; void *b;
        REAL(TL, OGL_glGetTexLevelParameteriv)(tgt, 0, 0x1000, &w); REAL(TL, OGL_glGetTexLevelParameteriv)(tgt, 0, 0x1001, &h);
        if (w > 0 && h > 0 && (b = HeapAlloc(GetProcessHeap(), 0, w * h * 4)) != NULL) { store_off(ps); REAL(TG, OGL_glGetTexImage)(tgt, 0, 0x1908, 0x1401, b); REAL(P_TS2, OGL_glTexSubImage2D)(tgt, 0, 0, 0, w, h, 0x1908, 0x1401, b); store_set(ps); HeapFree(GetProcessHeap(), 0, b); } }
    REAL(P_TPI, OGL_glTexParameteri)(tgt, 0x8191, 0);
    if (InterlockedIncrement(&n) <= 4) lprintf("glGenerateMipmap: texture %d\r\n", t);
}
static void WINAPI x_glActiveTexture(GLenum u) { g_unit = u - 0x84C0; if (real_active()) real_active()(u); }

/* ---- wrapped OpenGL 1.1 calls ---- */
void WINAPI glBindTexture(GLenum tgt, unsigned id) { PARK(); if (tgt == GLT_TEXTURE_2D && g_unit < 8) g_bound[g_unit] = id; REAL(P_UU, OGL_glBindTexture)(tgt, id); }
/* x, y, w, h of padded texture t were written from px: where that touches the right or upper edge, the edge once more in the padding,
 * so that linear filtering does not mix in what is there */
static void pad_edges(int t, int x, int y, int w, int h, GLenum fmt, GLenum type, const void *px)
{
    typedef void (WINAPI *T)(GLenum, int); T ps = REAL(T, OGL_glPixelStorei); int rl = 0, sr = 0, sp = 0, tw = g_tx[t].w, th = g_tx[t].h, r = x + w == tw && g_tx[t].pw > tw, u = y + h == th && g_tx[t].ph > th;
    if ((!r && !u) || !px || w <= 0 || h <= 0) return;
    REAL(P_IV, OGL_glGetIntegerv)(0x0CF2, &rl); REAL(P_IV, OGL_glGetIntegerv)(0x0CF3, &sr); REAL(P_IV, OGL_glGetIntegerv)(0x0CF4, &sp);
    if (!rl) ps(0x0CF2, w);
    if (r) { ps(0x0CF4, sp + w - 1); REAL(P_TS2, OGL_glTexSubImage2D)(GLT_TEXTURE_2D, 0, tw, y, 1, h, fmt, type, px); }
    if (u) { ps(0x0CF3, sr + h - 1); if (r) REAL(P_TS2, OGL_glTexSubImage2D)(GLT_TEXTURE_2D, 0, tw, th, 1, 1, fmt, type, px); ps(0x0CF4, sp); REAL(P_TS2, OGL_glTexSubImage2D)(GLT_TEXTURE_2D, 0, x, th, w, 1, fmt, type, px); }
    ps(0x0CF2, rl); ps(0x0CF3, sr); ps(0x0CF4, sp);
}
/* Small pieces of GL_RGBA bytes (Minecraft 1.13+ sends its animated textures so, some 150 a frame) go to the driver as GL_BGRA 8_8_8_8_REV, the chip's own
 * order and what Minecraft 1.12 sends. Returns the pixels, tightly packed, and the program's unpack settings in o; NULL: send them as they are */
static DWORD g_swz[64 * 64];
static const void *swizzle(int w, int h, GLenum fmt, GLenum type, const void *px, int *o)
{
    typedef void (WINAPI *T)(GLenum, int); T ps; int i, x, y, rl; const BYTE *b; DWORD *q = g_swz;
    if (g_fbo <= 0 || !px || fmt != 0x1908 || type != 0x1401 || w <= 0 || h <= 0 || w > 64 || h > 64) return NULL;
    for (i = 0; i < 4; i++) { o[i] = i == 3 ? 4 : 0; REAL(P_IV, OGL_glGetIntegerv)(PSTORE[4 + i], &o[i]); }
    rl = (o[0] > 0 ? o[0] : w) * 4; if (o[3] == 8 && rl & 4) rl += 4;
    b = (const BYTE *)px + o[1] * rl + o[2] * 4;
    for (y = 0; y < h; y++, b += rl) for (x = 0; x < w; x++) { DWORD v = ((const DWORD *)b)[x]; *q++ = (v & 0xFF00FF00) | (v >> 16 & 0xFF) | (v & 0xFF) << 16; }
    ps = REAL(T, OGL_glPixelStorei); for (i = 0; i < 3; i++) if (o[i]) ps(PSTORE[4 + i], 0);
    if (o[3] != 4) ps(PSTORE[7], 4);
    return g_swz;
}
static void swizzled(const int *o) { typedef void (WINAPI *T)(GLenum, int); T ps = REAL(T, OGL_glPixelStorei); int i; for (i = 0; i < 4; i++) if (o[i] != (i == 3 ? 4 : 0)) ps(PSTORE[4 + i], o[i]); }
void WINAPI glTexSubImage2D(GLenum tgt, int lvl, int x, int y, int w, int h, GLenum fmt, GLenum type, const void *px)
{
    int t = 0; if (g_held && g_unit < 8 && g_bound[g_unit] == g_fb[g_held].tex) dir_flush();
    { int o[4]; const void *q = swizzle(w, h, fmt, type, px, o); if (q) { REAL(P_TS2, OGL_glTexSubImage2D)(tgt, lvl, x, y, w, h, 0x80E1, 0x8367, q); swizzled(o); } else REAL(P_TS2, OGL_glTexSubImage2D)(tgt, lvl, x, y, w, h, fmt, type, px); }
    if (!g_npot_any || tgt != GLT_TEXTURE_2D || lvl) return;
    REAL(P_IV, OGL_glGetIntegerv)(0x8069, &t); if (t > 0 && t < TX_MAX && g_tx[t].w) pad_edges(t, x, y, w, h, fmt, type, px);
}
void WINAPI glTexImage2D(GLenum tgt, int lvl, int ifmt, int w, int h, int border, GLenum fmt, GLenum type, const void *px)
{
    if (fbo_mode() && g_npot && tgt == GLT_TEXTURE_2D && w > 0 && h > 0) {
        int t = 0; REAL(P_IV, OGL_glGetIntegerv)(0x8069, &t);
        if (t > 0 && t < TX_MAX) {
            if (lvl == 0) {
                int pw = pot(w), ph = pot(h);
                if (pw == w && ph == h) g_tx[t].w = 0;
                else {
                    static LONG n; GLenum f = fmt;
                    REAL(P_TI2, OGL_glTexImage2D)(tgt, 0, ifmt, pw, ph, 0, f, type, NULL);
                    if (px) REAL(P_TS2, OGL_glTexSubImage2D)(tgt, 0, 0, 0, w, h, fmt, type, px);
                    g_tx[t].w = w; g_tx[t].h = h; g_tx[t].pw = pw; g_tx[t].ph = ph; g_npot_any = 1; pad_edges(t, 0, 0, w, h, fmt, type, px);
                    if (InterlockedIncrement(&n) <= 40) lprintf("texture %d: %dx%d made as %dx%d\r\n", t, w, h, pw, ph);
                    return;
                }
            } else if (g_tx[t].w) return;                       /* a padded texture has level 0 only */
        }
    }
    REAL(P_TI2, OGL_glTexImage2D)(tgt, lvl, ifmt, w, h, border, fmt, type, px);
}
#include "ogl_glsl.c"
#define BEFORE_DRAW() do { if (g_fbo > 0) fb_draws(0); if (g_glsl > 0 && g_prog) glsl_apply(); else if (g_fbo > 0) coords_push(); } while (0)
void WINAPI glDrawArrays(GLenum m, int first, int n) { if (g_held && dir_draw(m, first, n, g_glsl > 0 && g_prog)) return; g_first = first; g_itype = 0; BEFORE_DRAW(); REAL(P_DA, OGL_glDrawArrays)(m, first, n); glsl_after(); if (g_scaled) coords_pop(); }
void WINAPI glDrawElements(GLenum m, int n, GLenum t, const void *i) { g_itype = t; g_iptr = i; BEFORE_DRAW(); REAL(P_DE, OGL_glDrawElements)(m, n, t, i); glsl_after(); if (g_scaled) coords_pop(); }
void WINAPI glCallList(unsigned l) { if (g_fbo > 0) { fb_draws(0); coords_push(); } GLU(glCallList, l); if (g_scaled) coords_pop(); }
void WINAPI glCallLists(int n, GLenum t, const void *l) { typedef void (WINAPI *T)(int, GLenum, const void *); if (g_fbo > 0) { fb_draws(0); coords_push(); } REAL(T, OGL_glCallLists)(n, t, l); if (g_scaled) coords_pop(); }
void WINAPI glBegin(GLenum m) { if (g_fbo > 0) { fb_draws(0); coords_push(); } GLU(glBegin, m); }
void WINAPI glEnd(void) { GL0(glEnd); if (g_scaled) coords_pop(); }
/* reading a padded texture back: the program must get the w x h it knows, not the larger one behind it */
static int pixel_bytes(GLenum f, GLenum t)
{
    int n = f == 0x1908 || f == 0x80E1 ? 4 : f == 0x1907 || f == 0x80E0 ? 3 : f == 0x190A ? 2 : 1;     /* RGBA BGRA, RGB BGR, LUMINANCE_ALPHA, one channel */
    switch (t) { case 0x1400: case 0x1401: return n; case 0x1402: case 0x1403: return 2 * n; case 0x1404: case 0x1405: case 0x1406: return 4 * n;
    case 0x8035: case 0x8036: case 0x8367: case 0x8368: return 4; case 0x8033: case 0x8034: case 0x8363: case 0x8364: case 0x8365: case 0x8366: return 2; case 0x8032: case 0x8362: return 1; }
    return 0;
}
void WINAPI glGetTexImage(GLenum tgt, int lvl, GLenum fmt, GLenum type, void *px)
{
    typedef void (WINAPI *TG)(GLenum, int, GLenum, GLenum, void *); int t = 0, bpp;
    if (g_fbo > 0 && tgt == GLT_TEXTURE_2D) { int b, f = g_held ? g_held : (int)g_cur_fb; REAL(P_IV, OGL_glGetIntegerv)(0x8069, &b); if (f && g_fb[f].stale && b && g_fb[f].tex == (unsigned)b) { if (g_hclr) dir_flush(); else fb_copy(f); } }      /* a screenshot */
    if (g_npot_any && tgt == GLT_TEXTURE_2D) REAL(P_IV, OGL_glGetIntegerv)(0x8069, &t);
    if (t > 0 && t < TX_MAX && g_tx[t].w) {
        int w = g_tx[t].w, h = g_tx[t].h, pw = g_tx[t].pw, ph = g_tx[t].ph, al, rl, y, ps[8]; DWORD s, d; BYTE *b;
        if (lvl || !px || !(bpp = pixel_bytes(fmt, type))) { lprintf("glGetTexImage of padded texture %d: level %d format %04x type %04x not done\r\n", t, lvl, fmt, type); return; }
        s = pw * bpp; if (!(b = (BYTE *)HeapAlloc(GetProcessHeap(), 0, s * ph))) return;
        store_off(ps); al = ps[3] < 1 ? 1 : ps[3]; rl = ps[0]; d = ((rl > 0 ? rl : w) * bpp + al - 1) / al * al; px = (BYTE *)px + ps[1] * d + ps[2] * bpp;
        REAL(TG, OGL_glGetTexImage)(tgt, 0, fmt, type, b); store_set(ps);
        for (y = 0; y < h; y++) CopyMemory((BYTE *)px + y * d, b + y * s, w * bpp);
        HeapFree(GetProcessHeap(), 0, b); return;
    }
    REAL(TG, OGL_glGetTexImage)(tgt, lvl, fmt, type, px);
}
static int padded_size(GLenum tgt, int lvl, GLenum p, int *v)
{
    int t = 0; if (!g_npot_any || tgt != GLT_TEXTURE_2D || lvl || !v || (p != 0x1000 && p != 0x1001)) return 0;
    REAL(P_IV, OGL_glGetIntegerv)(0x8069, &t); if (t <= 0 || t >= TX_MAX || !g_tx[t].w) return 0;
    *v = p == 0x1000 ? g_tx[t].w : g_tx[t].h; return 1;
}
void WINAPI glGetTexLevelParameteriv(GLenum tgt, int lvl, GLenum p, int *v) { typedef void (WINAPI *T)(GLenum, int, GLenum, int *); if (!padded_size(tgt, lvl, p, v)) REAL(T, OGL_glGetTexLevelParameteriv)(tgt, lvl, p, v); }
void WINAPI glGetTexLevelParameterfv(GLenum tgt, int lvl, GLenum p, float *v) { typedef void (WINAPI *T)(GLenum, int, GLenum, float *); int i; if (padded_size(tgt, lvl, p, &i)) *v = (float)i; else REAL(T, OGL_glGetTexLevelParameterfv)(tgt, lvl, p, v); }
static GLenum fbo_clear(GLenum mask)            /* what is left to clear */
{
    GLubyte cm[4] = { 1, 1, 1, 1 }; int full = 0;
    if (g_fbo <= 0) return mask;
    if (g_held && !g_cur_fb) {                                   /* the window before a picture is drawn over it, this one or (shown) the next: colour later or never */
        if (!(mask & 0x4000)) return mask;
        REAL(P_BV, OGL_glGetBooleanv)(0x0C23, cm);
        if (!REAL(P_ISE, OGL_glIsEnabled)(0x0C11) && cm[0] && cm[1] && cm[2]) { REAL(P_FV, OGL_glGetFloatv)(0x0C22, g_hcol); g_hclr = 1; return mask & ~0x4000u; }
    }
    if (g_restore && (mask & 0x4000) && !REAL(P_ISE, OGL_glIsEnabled)(0x0C11)) { REAL(P_BV, OGL_glGetBooleanv)(0x0C23, cm); full = cm[0] && cm[1] && cm[2] && cm[3]; }
    fb_draws(full); return mask;
}
/* reading the framebuffer just bound: its picture must be in the back buffer first */
void WINAPI glReadPixels(int x, int y, int w, int h, GLenum f, GLenum t, void *px)
{
    typedef void (WINAPI *T)(int, int, int, int, GLenum, GLenum, void *);
    if (g_held && !g_cur_fb && g_hclr) dir_flush();
    if (g_fbo > 0 && g_restore) { int ps[8]; BYTE b[4]; fb_draws(0); store_off(ps); REAL(T, OGL_glReadPixels)(0, 0, 1, 1, 0x1908, 0x1401, b); store_set(ps); }      /* ATI's Windows 98 driver: the first read after drawing can give the picture before */
    REAL(T, OGL_glReadPixels)(x, y, w, h, f, t, px);
}
void WINAPI glCopyTexSubImage2D(GLenum g, int l, int x, int y, int sx, int sy, int w, int h)
{
    P_CTS f = REAL(P_CTS, OGL_glCopyTexSubImage2D); int t = 0; if (g_held && !g_cur_fb && g_hclr) dir_flush();
    if (g_fbo > 0 && g_restore) fb_draws(0);
    f(g, l, x, y, sx, sy, w, h);
    if (g_npot_any && g == GLT_TEXTURE_2D && !l && w > 0 && h > 0) REAL(P_IV, OGL_glGetIntegerv)(0x8069, &t);
    if (t > 0 && t < TX_MAX && g_tx[t].w) {                      /* its edges in the padding, as in pad_edges */
        int tw = g_tx[t].w, th = g_tx[t].h, r = x + w == tw && g_tx[t].pw > tw, u = y + h == th && g_tx[t].ph > th;
        if (r) f(g, 0, tw, y, sx + w - 1, sy, 1, h);
        if (u) f(g, 0, x, th, sx, sy + h - 1, w, 1);
        if (r && u) f(g, 0, tw, th, sx + w - 1, sy + h - 1, 1, 1);
    }
}
void WINAPI glCopyTexImage2D(GLenum g, int l, GLenum f, int x, int y, int w, int h, int b) { typedef void (WINAPI *T)(GLenum, int, GLenum, int, int, int, int, int); if (g_held && !g_cur_fb && g_hclr) dir_flush(); if (g_fbo > 0 && g_restore) fb_draws(0); REAL(T, OGL_glCopyTexImage2D)(g, l, f, x, y, w, h, b); }
/* Each context has its own state, and contexts that share their lists have one set of names. The variables above hold those of
 * the context in use (g_cx); wglMakeCurrent puts them away and fetches the other context's. While the context in use is
 * current on another thread nothing is exchanged: both threads work on the same variables. */
typedef struct { void *p; DWORD n; } CXV;
#define V(x) { &x, sizeof x }
static const CXV CX_NAMES[] = { V(g_sh), V(g_pr), V(g_disc), V(g_tx), V(g_fb), V(g_npot_any), V(g_aux), V(g_aux_w), V(g_aux_h), V(g_aux_pw), V(g_aux_ph), { NULL, 0 } };
static const CXV CX_STATE[] = { V(g_at), V(g_ap), V(g_prog), V(g_abuf), V(g_bound), V(g_unit), V(g_cur_fb), V(g_rb_bound), V(g_touched), V(g_restore), V(g_held), V(g_hclr), V(g_shown), V(g_hcol), V(g_scaled), { NULL, 0 } };
#undef V
typedef struct { int refs; BYTE *kept; } CXN;                    /* names, for one or more contexts */
typedef struct CX { struct CX *next; HGLRC rc; CXN *names; BYTE *kept; } CX;
static CX *g_cxs, *g_cx; static CXN *g_cxn; static DWORD g_cx_thread;      /* all; in use: context, names, the thread it is current on */
static void cx_zero(const CXV *v) { for (; v->p; v++) ZeroMemory(v->p, v->n); }
static void cx_put(const CXV *v, BYTE **k)
{
    const CXV *i; DWORD n = 0; BYTE *b;
    for (i = v; i->p; i++) n += i->n;
    if ((b = *k = (BYTE *)HeapAlloc(GetProcessHeap(), 0, n)) != NULL) for (i = v; i->p; i++) { CopyMemory(b, i->p, i->n); b += i->n; }
}
static void cx_get(const CXV *v, BYTE **k)
{
    BYTE *b = *k; if (!b) { cx_zero(v); return; }
    for (; v->p; v++) { CopyMemory(v->p, b, v->n); b += v->n; }
    HeapFree(GetProcessHeap(), 0, *k); *k = NULL;
}
static CX *cx_find(HGLRC rc)
{
    CX *c; for (c = g_cxs; c; c = c->next) if (c->rc == rc) return c;
    if (!(c = (CX *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *c))) return NULL;
    if (!(c->names = (CXN *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *c->names))) { HeapFree(GetProcessHeap(), 0, c); return NULL; }
    c->names->refs = 1; c->rc = rc; c->next = g_cxs; g_cxs = c; return c;
}
static void cx_names(CXN *n) { if (n == g_cxn) return; if (g_cxn) cx_put(CX_NAMES, &g_cxn->kept); cx_get(CX_NAMES, &n->kept); g_cxn = n; }
static void cx_current(HGLRC rc)
{
    CX *c; DWORD t = GetCurrentThreadId();
    if (!g_fbo && g_glsl <= 0) return;                           /* nothing is emulated in this program */
    EnterCriticalSection(&g_cs);
    if (!rc) { if (g_cx_thread == t) g_cx_thread = 0; }
    else if ((!g_cx_thread || g_cx_thread == t) && (c = cx_find(rc)) != NULL) {
        if (c != g_cx) { if (g_cx) cx_put(CX_STATE, &g_cx->kept); cx_names(c->names); cx_get(CX_STATE, &c->kept); g_cx = c; }
        g_cx_thread = t;
    }
    LeaveCriticalSection(&g_cs);
}
static void cx_unname(CXN *n)                                    /* one context fewer has these names */
{
    int i; if (--n->refs) return;
    cx_names(n);                                                 /* the last: the shaders' texts are freed too */
    for (i = 0; i < SH_MAX; i++) if (g_sh[i].src) HeapFree(GetProcessHeap(), 0, g_sh[i].src);
    cx_zero(CX_NAMES); g_cxn = NULL; HeapFree(GetProcessHeap(), 0, n);
}
static void cx_share(HGLRC a, HGLRC b)                           /* b gets a's names */
{
    CX *x, *y; CXN *n; if (!g_fbo && g_glsl <= 0) return;
    EnterCriticalSection(&g_cs);
    if ((x = cx_find(a)) != NULL && (y = cx_find(b)) != NULL && x->names != y->names) { n = y->names; y->names = x->names; x->names->refs++; cx_unname(n); if (g_cx) cx_names(g_cx->names); }
    LeaveCriticalSection(&g_cs);
}
static void cx_delete(HGLRC rc)
{
    CX **p, *c;
    EnterCriticalSection(&g_cs);
    for (p = &g_cxs; (c = *p) != NULL && c->rc != rc; p = &c->next) ;
    if (c) {
        *p = c->next; if (c == g_cx) { cx_zero(CX_STATE); g_cx = NULL; g_cx_thread = 0; }
        cx_unname(c->names); if (g_cx) cx_names(g_cx->names);
        if (c->kept) HeapFree(GetProcessHeap(), 0, c->kept);
        HeapFree(GetProcessHeap(), 0, c);
    }
    LeaveCriticalSection(&g_cs);
}
/* names wglGetProcAddress answers from here */
static const struct { const char *n; void *f; } FBO_FN[] = {
#define X(n) { #n, (void *)x_##n }, { #n "EXT", (void *)x_##n }
    X(glGenFramebuffers), X(glBindFramebuffer), X(glDeleteFramebuffers), X(glIsFramebuffer), X(glCheckFramebufferStatus), X(glFramebufferTexture1D), X(glFramebufferTexture2D), X(glFramebufferTexture3D),
    X(glFramebufferRenderbuffer), X(glGenRenderbuffers), X(glDeleteRenderbuffers), X(glBindRenderbuffer), X(glIsRenderbuffer), X(glRenderbufferStorage), X(glGetRenderbufferParameteriv),
    X(glGetFramebufferAttachmentParameteriv), X(glGenerateMipmap),
#undef X
    { "glActiveTexture", (void *)x_glActiveTexture }, { "glActiveTextureARB", (void *)x_glActiveTexture },
    { "glBindTexture", (void *)glBindTexture }, { "glTexImage2D", (void *)glTexImage2D }, { "glDrawArrays", (void *)glDrawArrays }, { "glDrawElements", (void *)glDrawElements },
    { "glCallList", (void *)glCallList }, { "glCallLists", (void *)glCallLists }, { "glBegin", (void *)glBegin }, { "glEnd", (void *)glEnd }, { "glTexSubImage2D", (void *)glTexSubImage2D }, { "glReadPixels", (void *)glReadPixels }, { "glCopyTexSubImage2D", (void *)glCopyTexSubImage2D }, { "glCopyTexImage2D", (void *)glCopyTexImage2D }, { "glGetTexImage", (void *)glGetTexImage }, { "glGetTexLevelParameteriv", (void *)glGetTexLevelParameteriv }, { "glGetTexLevelParameterfv", (void *)glGetTexLevelParameterfv },
};
static void *fbo_proc(const char *name) { int i; if ((ULONG_PTR)name <= 0xFFFF || !fbo_mode()) return NULL; for (i = 0; i < (int)(sizeof FBO_FN / sizeof FBO_FN[0]); i++) if (!lstrcmpA(FBO_FN[i].n, name)) return FBO_FN[i].f; return NULL; }
