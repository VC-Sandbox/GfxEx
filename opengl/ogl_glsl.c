/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * ogl_glsl.c - the part of OpenGL 2.0 that cocos2d-x 2.x games use, on a driver without it. Part of gfxogl.c.
 *
 * Such a game draws everything with a handful of tiny GLSL programs: position x matrix, a colour, one texture. Each of them is
 * exactly what the fixed functions of OpenGL 1.x do, at full speed on old cards. So a program's source is not compiled: it is
 * brought into a plain form (comments, #ifdef GL_ES and spaces removed) and compared with the known bodies below; the names in
 * it may be any. At a draw the program's attributes, matrix, colour and alpha limit are given to the fixed functions.
 * A fragment shader that is not one of these is drawn as "colour x texture" and logged, not refused: these games stop
 * otherwise. Only for programs glsl_mode() names; Minecraft up to 1.12 would switch its own shaders on.
 */
#define SH_MAX 256
#define PR_MAX 128
#define UN_MAX 20
#define AT_MAX 16
enum { K_COLOR = 1, K_TEX, K_COLTEX, K_COLTEX_ATEST, K_COLTEX_A8, K_DISC };
typedef struct { char n[40]; BYTE type; int count; float v[16]; } UNI;
static struct { BYTE used, frag, ok; char *src; } g_sh[SH_MAX];
static struct { BYTE used, linked, kind, premul; unsigned vs, fs; struct { char n[40]; int loc; } bind[AT_MAX]; int nbind; UNI u[UN_MAX]; int nu;
    int a_pos, a_col, a_tex, u_mvp, u_p, u_mv, u_col, u_alpha, u_psize; DWORD serial; } g_pr[PR_MAX];
static struct { BYTE en, norm; int size; GLenum type; int stride; const void *p; unsigned buf; float cur[4]; } g_at[AT_MAX];
static unsigned g_prog, g_abuf; static int g_glsl = -1;
typedef void (WINAPI *P_BB)(GLenum, unsigned); typedef void (WINAPI *P_PTR)(int, GLenum, int, const void *); typedef void (WINAPI *P_C4)(const float *);
static struct { int set, texon, disc, atest, texa, kind; unsigned prog; DWORD serial; float ts, tt, tx; BYTE cs[3]; unsigned buf; float aref; } g_ap;       /* what the fixed functions are set to */
static unsigned g_disc;
static P_BB real_bindbuf(void) { static P_BB f; typedef PROC (WINAPI *T)(LPCSTR); if (!f) f = (P_BB)REAL(T, OGL_wglGetProcAddress)("glBindBufferARB"); return f; }

/* 1 = this program gets OpenGL 2.0 from here: a cocos2d-x 2.x game on a driver without GLSL (GFXEX_GL20=1 / 0 forces; 2: also on others) */
static int glsl_mode(void)
{
    const char *e; char v[8] = ""; int force = -1;
    if (g_glsl >= 0) return g_glsl;
    e = real_ext(); if (!e) return 0;
    if (GetEnvironmentVariableA("GFXEX_GL20", v, sizeof v)) force = v[0] - '0';
    if (force != 2 && has_ext(e, "GL_ARB_fragment_shader")) g_glsl = 0;
    else g_glsl = force >= 0 ? force != 0 : GetModuleHandleA("libcocos2d.dll") != NULL;
    if (g_glsl) lputs("OpenGL 2.0 from this layer: small GLSL programs drawn with fixed functions\r\n");
    return g_glsl;
}

/* ---- source text ---- */
static int idc(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static int starts(const char *p, const char *w) { while (*w) if (*p++ != *w++) return 0; return 1; }
static const char *find(const char *s, const char *w) { for (; *s; s++) if (starts(s, w)) return s; return NULL; }
/* comments out, preprocessor (only GL_ES tests, undefined here), every space out except between two words */
static char *plain(const char *s)
{
    int n = lstrlenA(s), k = 0, skip = 0, depth = 0, bol = 1; char *o = (char *)HeapAlloc(GetProcessHeap(), 0, n + 2); int st[16] = { 0 };
    if (!o) return NULL;
    while (*s) {
        if (s[0] == '/' && s[1] == '/') { while (*s && *s != '\n') s++; continue; }
        if (s[0] == '/' && s[1] == '*') { s += 2; while (*s && !(s[0] == '*' && s[1] == '/')) s++; if (*s) s += 2; continue; }
        if (bol && (*s == ' ' || *s == '\t' || *s == '\r')) { s++; continue; }
        if (bol && *s == '#') {
            const char *q = s + 1; while (*q == ' ' || *q == '\t') q++;
            if (starts(q, "ifdef") || starts(q, "ifndef") || (starts(q, "if") && !idc(q[2]))) { int off = starts(q, "ifdef") ? 1 : 0; if (depth < 16) st[depth] = off; depth++; }
            else if (starts(q, "else") && depth && depth <= 16) st[depth - 1] ^= 1;
            else if (starts(q, "endif") && depth) depth--;
            {   int i; skip = 0; for (i = 0; i < depth && i < 16; i++) skip |= st[i]; }
            while (*s && *s != '\n') s++;
            continue;
        }
        if (*s == '\n') { bol = 1; s++; if (k && idc(o[k - 1]) && !skip) o[k++] = ' '; continue; }
        bol = 0;
        if (skip) { s++; continue; }
        if (*s == ' ' || *s == '\t' || *s == '\r') { if (k && idc(o[k - 1])) o[k++] = ' '; s++; continue; }
        if (k && o[k - 1] == ' ' && !idc(*s)) k--;
        o[k++] = *s++;
    }
    if (k && o[k - 1] == ' ') k--;
    o[k] = 0; return o;
}
/* compare s with pattern p; $a..$h stand for a name (the same letter: the same name). Returns the end in s, or NULL */
typedef struct { char n[8][40]; } CAP;
static const char *match(const char *s, const char *p, CAP *c)
{
    while (*p) {
        if (*p == '$') { char *d = c->n[p[1] - 'a']; int k = 0; char t[40]; while (idc(*s) && k < 39) t[k++] = *s++; t[k] = 0; if (!k) return NULL; if (*d) { if (lstrcmpA(d, t)) return NULL; } else lstrcpyA(d, t); p += 2; }
        else if (*s++ != *p++) return NULL;
    }
    return s;
}
static const char *body(const char *s) { const char *b = find(s, "void main("); if (!b) return NULL; while (*b && *b != '{') b++; return *b ? b + 1 : NULL; }

static int uni_find(int p, const char *n) { int i; for (i = 0; i < g_pr[p].nu; i++) if (!lstrcmpA(g_pr[p].u[i].n, n)) return i; return -1; }
static void uni_collect(int p, const char *s)               /* "uniform [precision] type name[..];" */
{
    while ((s = find(s, "uniform ")) != NULL) {
        char w[3][40]; int k = 0, i; s += 8;
        while (k < 3) { i = 0; while (idc(*s) && i < 39) w[k][i++] = *s++; w[k][i] = 0; k++; if (*s != ' ') break; s++; }
        if (k >= 2 && g_pr[p].nu < UN_MAX && uni_find(p, w[k - 1]) < 0) { UNI *u = &g_pr[p].u[g_pr[p].nu++]; ZeroMemory(u, sizeof *u); lstrcpyA(u->n, w[k - 1]); }
    }
}
static int attr_loc(int p, const char *n)
{
    int i; static const char *const D[4] = { "a_position", "a_color", "a_texCoord", "a_texcoord" };      /* the last: the engine binds a_texCoord, but one of its shaders declares it like this; drivers give it the free 2 */
    for (i = 0; i < g_pr[p].nbind; i++) if (!lstrcmpA(g_pr[p].bind[i].n, n)) return g_pr[p].bind[i].loc;
    for (i = 0; i < 4; i++) if (!lstrcmpA(D[i], n)) return i < 3 ? i : 2;
    if (g_pr[p].nbind < AT_MAX) { lstrcpynA(g_pr[p].bind[g_pr[p].nbind].n, n, 40); g_pr[p].bind[g_pr[p].nbind].loc = 3 + g_pr[p].nbind; return 3 + g_pr[p].nbind++; }
    return -1;
}
/* what varying v is in the vertex shader: an attribute (its location), or a uniform (-2 - index), -1 = unknown */
static int varying(int p, const char *vb, const char *v, BYTE *premul)
{
    const char *s = vb;
    while (s && *s && *s != '}') {
        CAP c; ZeroMemory(&c, sizeof c);
        if (match(s, "$a=$b;", &c) && !lstrcmpA(c.n[0], v)) { int u = uni_find(p, c.n[1]); return u >= 0 ? -2 - u : attr_loc(p, c.n[1]); }
        ZeroMemory(&c, sizeof c);
        if (match(s, "$a=vec4($b.rgb*$b.a,$b.a);", &c) && !lstrcmpA(c.n[0], v)) { *premul = 1; return attr_loc(p, c.n[1]); }
        while (*s && *s != ';') s++;
        if (*s) s++;
    }
    return -1;
}
static int link_program(int p)
{
    static const struct { const char *t; int kind; char col, tex, lim; } FS[] = {
        { "gl_FragColor=$a;}", K_COLOR, 'a', 0, 0 }, { "gl_FragColor=texture2D($s,$t);}", K_TEX, 0, 't', 0 },
        { "gl_FragColor=$a*texture2D($s,$t);}", K_COLTEX, 'a', 't', 0 }, { "gl_FragColor=texture2D($s,$t)*$a;}", K_COLTEX, 'a', 't', 0 },
        { "vec4 $b=texture2D($s,$t);if($b.a<=$c)discard;gl_FragColor=$b*$a;}", K_COLTEX_ATEST, 'a', 't', 'c' },
        { "vec4 $b=texture2D($s,$t);if($b.a<=$c)discard;gl_FragColor=$a*$b;}", K_COLTEX_ATEST, 'a', 't', 'c' },
        { "gl_FragColor=vec4($a.rgb,$a.a*texture2D($s,$t).a);}", K_COLTEX_A8, 'a', 't', 0 },
        { "gl_FragColor=$a*step(0.0,1.0-length($t));}", K_DISC, 'a', 't', 0 } };
    const char *vb, *fb, *s; int i, r; CAP c; char col[40] = "", tex[40] = "";
    if (!g_sh[g_pr[p].vs].src || !g_sh[g_pr[p].fs].src || !(vb = body(g_sh[g_pr[p].vs].src)) || !(fb = body(g_sh[g_pr[p].fs].src))) { lprintf("program %d: a shader is missing\r\n", p); return 0; }
    g_pr[p].nu = 0; uni_collect(p, g_sh[g_pr[p].vs].src); uni_collect(p, g_sh[g_pr[p].fs].src);
    g_pr[p].a_pos = g_pr[p].a_col = g_pr[p].a_tex = g_pr[p].u_mvp = g_pr[p].u_p = g_pr[p].u_mv = g_pr[p].u_col = g_pr[p].u_alpha = g_pr[p].u_psize = -1; g_pr[p].premul = 0; g_pr[p].kind = 0;
    for (s = vb; *s && *s != '}';) {                         /* position and point size */
        ZeroMemory(&c, sizeof c);
        if (match(s, "gl_Position=$a*$b*$c;", &c)) { g_pr[p].u_p = uni_find(p, c.n[0]); g_pr[p].u_mv = uni_find(p, c.n[1]); g_pr[p].a_pos = attr_loc(p, c.n[2]); }
        else { ZeroMemory(&c, sizeof c); if (match(s, "gl_Position=$a*$b;", &c) || (ZeroMemory(&c, sizeof c), match(s, "gl_Position=($a)*$b;", &c))) { g_pr[p].u_mvp = uni_find(p, c.n[0]); g_pr[p].a_pos = attr_loc(p, c.n[1]); } }
        ZeroMemory(&c, sizeof c); if (match(s, "gl_PointSize=$a;", &c)) g_pr[p].u_psize = uni_find(p, c.n[0]);
        while (*s && *s != ';') s++;
        if (*s) s++;
    }
    for (i = 0; i < (int)(sizeof FS / sizeof FS[0]); i++) {
        char pat[120]; int k; ZeroMemory(&c, sizeof c); lstrcpyA(pat, FS[i].t); for (k = 0; pat[k]; k++) if (pat[k] == '$') pat[k + 1] = pat[k + 1] == 's' ? 'g' : pat[k + 1] == 't' ? 'h' : pat[k + 1];
        if (!match(fb, pat, &c)) continue;
        g_pr[p].kind = FS[i].kind; if (FS[i].col) lstrcpyA(col, c.n[0]); if (FS[i].tex) lstrcpyA(tex, c.n[7]); if (FS[i].lim) g_pr[p].u_alpha = uni_find(p, c.n[2]);
        break;
    }
    if (!g_pr[p].kind) { const char *f = find(fb, "texture2D("); lprintf("program %d: unknown fragment shader, drawn as colour x texture: %.700s\r\n", p, fb); g_pr[p].kind = f ? K_COLTEX : K_COLOR; ZeroMemory(&c, sizeof c); if (f && match(f, "texture2D($a,$b)", &c)) lstrcpyA(tex, c.n[1]); lstrcpyA(col, find(g_sh[g_pr[p].fs].src, "v_fragmentColor") ? "v_fragmentColor" : ""); }
    if (*col) { r = uni_find(p, col); if (r >= 0) g_pr[p].u_col = r; else { r = varying(p, vb, col, &g_pr[p].premul); if (r <= -2) g_pr[p].u_col = -2 - r; else g_pr[p].a_col = r; } }
    if (*tex) g_pr[p].a_tex = varying(p, vb, tex, &g_pr[p].premul);
    lprintf("program %d: kind %d, position %d colour %d%s texture %d, matrix %d (%d x %d), colour uniform %d, alpha %d\r\n", p, g_pr[p].kind, g_pr[p].a_pos, g_pr[p].a_col, g_pr[p].premul ? " (x alpha)" : "", g_pr[p].a_tex, g_pr[p].u_mvp, g_pr[p].u_p, g_pr[p].u_mv, g_pr[p].u_col, g_pr[p].u_alpha);
    return g_pr[p].a_pos >= 0 && (g_pr[p].u_mvp >= 0 || (g_pr[p].u_p >= 0 && g_pr[p].u_mv >= 0));
}

/* ---- a draw with a program ---- */
static void env_mode(int u, int kind) { typedef void (WINAPI *T)(GLenum, GLenum, int); T e = REAL(T, OGL_glTexEnvi); (void)u;
    if (kind == 2) { e(0x2300, 0x2200, 0x8570); e(0x2300, 0x8571, 0x2100); e(0x2300, 0x8580, 0x1702); e(0x2300, 0x8590, 0x0300); e(0x2300, 0x8581, 0x8577); e(0x2300, 0x8591, 0x0300); e(0x2300, 0x8572, 0x1E01); e(0x2300, 0x8588, 0x1702); e(0x2300, 0x8598, 0x0302); }      /* texture.rgb * colour.rgb, texture.a */
    else if (kind == 0) e(0x2300, 0x2200, 0x2100);                                                          /* MODULATE */
    else { e(0x2300, 0x2200, 0x8570); e(0x2300, 0x8571, 0x2100); e(0x2300, 0x8580, 0x8578); e(0x2300, 0x8590, 0x0300); e(0x2300, 0x8581, 0x8577); e(0x2300, 0x8591, 0x0302); e(0x2300, 0x8572, 0x1E01); e(0x2300, 0x8588, 0x8578); e(0x2300, 0x8598, 0x0302); } }      /* previous.rgb * primary.a, previous.a */
static void disc_unit1(int on)
{
    if (!real_active()) return;
    real_active()(0x84C1);
    if (on) { REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, g_disc); env_mode(1, 1); GLU(glEnable, GLT_TEXTURE_2D); } else { GLU(glDisable, GLT_TEXTURE_2D); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, g_bound[1]); }
    real_active()(0x84C0);
}
static void pointer(int which, int loc)                       /* 0 position, 1 colour, 2 texture coordinates */
{
    static const GLenum CS[3] = { 0x8074, 0x8076, 0x8078 }; int on = loc >= 0 && g_at[loc].en;
    if (on != g_ap.cs[which]) { if (on) GLU(glEnableClientState, CS[which]); else GLU(glDisableClientState, CS[which]); g_ap.cs[which] = on; }
    if (!on) return;
    if (g_at[loc].buf != g_ap.buf && real_bindbuf()) { real_bindbuf()(0x8892, g_at[loc].buf); g_ap.buf = g_at[loc].buf; }
    if (which == 0) REAL(P_PTR, OGL_glVertexPointer)(g_at[loc].size, g_at[loc].type, g_at[loc].stride, g_at[loc].p);
    else if (which == 1) REAL(P_PTR, OGL_glColorPointer)(g_at[loc].size, g_at[loc].type, g_at[loc].stride, g_at[loc].p);
    else REAL(P_PTR, OGL_glTexCoordPointer)(g_at[loc].size, g_at[loc].type, g_at[loc].stride, g_at[loc].p);
}
static int g_first; static GLenum g_itype; static const void *g_iptr;
/* the first vertex of a glDrawElements, from the program's memory or its index buffer */
static int first_index(void)
{
    int b = 0; BYTE c[4] = { 0 }; const BYTE *q = (const BYTE *)g_iptr; int n = g_itype == 0x1401 ? 1 : g_itype == 0x1403 ? 2 : 4;
    if (real_bindbuf()) REAL(P_IV, OGL_glGetIntegerv)(0x8895, &b);
    if (b) { typedef void (WINAPI *T)(GLenum, INT_PTR, INT_PTR, void *); typedef PROC (WINAPI *TP)(LPCSTR); static T f; if (!f) f = (T)REAL(TP, OGL_wglGetProcAddress)("glGetBufferSubDataARB"); if (f) f(0x8893, (INT_PTR)q, n, c); }
    else if (q) CopyMemory(c, q, n);
    return *(int *)c;
}
/* the fragments' alpha is not used (stencil only, or no blending): the texture's alone can go to the alpha test, as in the shader */
static int alpha_unused(void)
{
    int f = 0; if (!REAL(P_ISE, OGL_glIsEnabled)(0x0BE2)) return 1;
    if (!REAL(P_ISE, OGL_glIsEnabled)(0x0B90)) return 0;
    REAL(P_IV, OGL_glGetIntegerv)(0x0B92, &f); return f == 0x0200;
}
/* the first vertex's alpha: the shader tests the texture's alpha, the fixed test sees texture x vertex, so the limit is scaled by it */
static float first_alpha(int p)
{
    int l = g_pr[p].a_col; BYTE c[4]; const BYTE *q;
    if (l < 0) return g_pr[p].u_col >= 0 ? g_pr[p].u[g_pr[p].u_col].v[3] : 1;
    if (!g_at[l].en) return g_at[l].cur[3];
    if (g_at[l].type != 0x1401 || g_at[l].size != 4) return 1;
    if (g_itype) g_first = first_index();
    q = (const BYTE *)g_at[l].p + g_first * (g_at[l].stride ? g_at[l].stride : 4);
    if (g_at[l].buf) {
        typedef void (WINAPI *T)(GLenum, INT_PTR, INT_PTR, void *); typedef PROC (WINAPI *TP)(LPCSTR); static T f; if (!f) f = (T)REAL(TP, OGL_wglGetProcAddress)("glGetBufferSubDataARB");
        if (!f || !real_bindbuf()) return 1;
        if (g_at[l].buf != g_ap.buf) { real_bindbuf()(0x8892, g_at[l].buf); g_ap.buf = g_at[l].buf; }
        c[3] = 255; f(0x8892, (INT_PTR)q, 4, c); return c[3] / 255.0f;
    }
    return q[3] / 255.0f;
}
static void glsl_apply(void)
{
    static const float WHITE[4] = { 1, 1, 1, 1 }; int p = g_prog, kind = g_pr[p].kind, texon = kind != K_COLOR, disc = kind == K_DISC, at = kind == K_COLTEX_ATEST; unsigned unit = g_unit;
    if (unit && real_active()) real_active()(0x84C0);
    if (!g_ap.set) { ZeroMemory(&g_ap, sizeof g_ap); g_ap.set = 1; g_ap.texon = g_ap.atest = -1; g_ap.ts = -1; g_ap.buf = g_abuf; g_ap.prog = 0; GLU(glDisable, 0x0B50); GLU(glMatrixMode, 0x1700); GL0(glLoadIdentity); env_mode(0, 0); }
    if (disc && !g_disc) {
        static BYTE t[128 * 128]; int x, y; for (y = 0; y < 128; y++) for (x = 0; x < 128; x++) { int a = 2 * x - 127, b = 2 * y - 127; t[y * 128 + x] = a * a + b * b <= 127 * 127 ? 255 : 0; }
        REAL(P_GEN, OGL_glGenTextures)(1, &g_disc); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, g_disc); REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2801, 0x2600); REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2800, 0x2600); REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2802, 0x2900); REAL(P_TPI, OGL_glTexParameteri)(GLT_TEXTURE_2D, 0x2803, 0x2900);
        {   typedef void (WINAPI *T)(GLenum, int); int al = 4; REAL(P_IV, OGL_glGetIntegerv)(0x0CF5, &al); REAL(T, OGL_glPixelStorei)(0x0CF5, 1); REAL(P_TI2, OGL_glTexImage2D)(GLT_TEXTURE_2D, 0, 0x804B, 128, 128, 0, 0x1909, 0x1401, t); REAL(T, OGL_glPixelStorei)(0x0CF5, al); }
        REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, g_bound[0]);
    }
    if (texon != g_ap.texon) { if (texon) GLU(glEnable, GLT_TEXTURE_2D); else GLU(glDisable, GLT_TEXTURE_2D); g_ap.texon = texon; }
    if (disc != g_ap.disc) { REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, disc ? g_disc : g_bound[0]); disc_unit1(disc && g_pr[p].premul); g_ap.disc = disc; }
    if (texon) {                                              /* texture matrix: disc, padded texture, or none */
        unsigned t = g_bound[0]; float s = 1, r = 1, o = 0; float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        if (disc) s = r = o = 0.5f; else if (t < TX_MAX && g_tx[t].w) { s = (float)g_tx[t].w / g_tx[t].pw; r = (float)g_tx[t].h / g_tx[t].ph; }
        if (s != g_ap.ts || r != g_ap.tt || o != g_ap.tx) { m[0] = s; m[5] = r; m[12] = m[13] = o; GLU(glMatrixMode, 0x1702); REAL(P_LM, OGL_glLoadMatrixf)(m); GLU(glMatrixMode, 0x1700); g_ap.ts = s; g_ap.tt = r; g_ap.tx = o; }
    }
    if (at != g_ap.atest) { if (at) GLU(glEnable, 0x0BC0); else GLU(glDisable, 0x0BC0); g_ap.atest = at; g_ap.aref = -1; }
    {   int ta = at && alpha_unused(); if (ta != g_ap.texa) { env_mode(0, ta ? 2 : 0); g_ap.texa = ta; } }
    if (at) { float a = g_pr[p].u_alpha >= 0 ? g_pr[p].u[g_pr[p].u_alpha].v[0] : 0; if (a > 0 && !g_ap.texa) a *= first_alpha(p); if (a != g_ap.aref) { typedef void (WINAPI *T)(GLenum, float); REAL(T, OGL_glAlphaFunc)(0x0204, a); g_ap.aref = a; } }
    if (g_ap.prog != g_prog || g_ap.serial != g_pr[p].serial) {
        const float *a = NULL; float x[16];
        if (g_pr[p].u_mvp >= 0) a = g_pr[p].u[g_pr[p].u_mvp].v;
        else { const float *l = g_pr[p].u[g_pr[p].u_p].v, *q = g_pr[p].u[g_pr[p].u_mv].v; int i, j; for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) x[4 * i + j] = l[j] * q[4 * i] + l[4 + j] * q[4 * i + 1] + l[8 + j] * q[4 * i + 2] + l[12 + j] * q[4 * i + 3]; a = x; }
        GLU(glMatrixMode, 0x1701); REAL(P_LM, OGL_glLoadMatrixf)(a); GLU(glMatrixMode, 0x1700);
        if (g_pr[p].u_psize >= 0 && g_pr[p].u[g_pr[p].u_psize].v[0] > 0) { typedef void (WINAPI *T)(float); REAL(T, OGL_glPointSize)(g_pr[p].u[g_pr[p].u_psize].v[0]); }
        g_ap.prog = g_prog; g_ap.serial = g_pr[p].serial;
    }
    pointer(0, g_pr[p].a_pos); pointer(1, g_pr[p].a_col); pointer(2, texon ? g_pr[p].a_tex : -1);
    if (!g_ap.cs[1]) REAL(P_C4, OGL_glColor4fv)(g_pr[p].u_col >= 0 ? g_pr[p].u[g_pr[p].u_col].v : g_pr[p].a_col >= 0 ? g_at[g_pr[p].a_col].cur : WHITE);
    if (g_ap.buf != g_abuf && real_bindbuf()) { real_bindbuf()(0x8892, g_abuf); g_ap.buf = g_abuf; }
    if (unit && real_active()) real_active()(0x84C0 + unit);
}

/* after a draw: the round dots' texture leaves the units, the program's own is bound again (it may change or fill it next) */
static void glsl_after(void)
{
    if (!g_ap.disc) return;
    if (g_unit && real_active()) real_active()(0x84C0);
    disc_unit1(0); REAL(P_UU, OGL_glBindTexture)(GLT_TEXTURE_2D, g_bound[0]); g_ap.disc = 0;
    if (g_unit && real_active()) real_active()(0x84C0 + g_unit);
}

/* ---- entry points ---- */
static unsigned WINAPI g_glCreateShader(GLenum t) { int i; for (i = 1; i < SH_MAX; i++) if (!g_sh[i].used) { ZeroMemory(&g_sh[i], sizeof g_sh[i]); g_sh[i].used = 1; g_sh[i].frag = t == 0x8B30; return i; } return 0; }
static void WINAPI g_glShaderSource(unsigned s, int n, const char *const *t, const int *len)
{
    int i, l = 1; char *a; if (s >= SH_MAX || !g_sh[s].used) return;
    for (i = 0; i < n; i++) l += len && len[i] >= 0 ? len[i] : lstrlenA(t[i]);
    if (!(a = (char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, l + 1))) return;
    for (l = 0, i = 0; i < n; i++) { int k = len && len[i] >= 0 ? len[i] : lstrlenA(t[i]); CopyMemory(a + l, t[i], k); l += k; }
    if (g_sh[s].src) HeapFree(GetProcessHeap(), 0, g_sh[s].src);
    g_sh[s].src = plain(a); HeapFree(GetProcessHeap(), 0, a);
}
static void WINAPI g_glCompileShader(unsigned s) { if (s < SH_MAX && g_sh[s].src) g_sh[s].ok = body(g_sh[s].src) != NULL; }
static void sh_free(unsigned s) { int i; if (g_sh[s].src) HeapFree(GetProcessHeap(), 0, g_sh[s].src); ZeroMemory(&g_sh[s], sizeof g_sh[s]); for (i = 1; i < PR_MAX; i++) { if (g_pr[i].vs == s) g_pr[i].vs = 0; if (g_pr[i].fs == s) g_pr[i].fs = 0; } }
static void WINAPI g_glDeleteShader(unsigned s)             /* now, or with the program that still has to be linked with it */
{
    int i; if (!s || s >= SH_MAX || !g_sh[s].used) return;
    for (i = 1; i < PR_MAX; i++) if (g_pr[i].used && !g_pr[i].linked && (g_pr[i].vs == s || g_pr[i].fs == s)) { g_sh[s].used = 2; return; }
    sh_free(s);
}
static void WINAPI g_glGetShaderiv(unsigned s, GLenum p, int *v) { *v = 0; if (s >= SH_MAX) return; if (p == 0x8B81) *v = g_sh[s].ok; else if (p == 0x8B4F) *v = g_sh[s].frag ? 0x8B30 : 0x8B31; else if (p == 0x8B88) *v = g_sh[s].src ? lstrlenA(g_sh[s].src) + 1 : 0; }
static void WINAPI g_info(unsigned s, int m, int *l, char *t) { (void)s; if (l) *l = 0; if (t && m > 0) *t = 0; }
static void WINAPI g_glGetShaderSource(unsigned s, int m, int *l, char *t) { if (t && m > 0) { *t = 0; if (s < SH_MAX && g_sh[s].src) lstrcpynA(t, g_sh[s].src, m); if (l) *l = lstrlenA(t); } }
static unsigned WINAPI g_glCreateProgram(void) { int i; for (i = 1; i < PR_MAX; i++) if (!g_pr[i].used) { ZeroMemory(&g_pr[i], sizeof g_pr[i]); g_pr[i].used = 1; return i; } return 0; }
static void WINAPI g_glDeleteProgram(unsigned p) { if (!p || p >= PR_MAX) return; if (p == g_ap.prog) g_ap.prog = 0; g_pr[p].used = 0; if (g_pr[p].vs && g_sh[g_pr[p].vs].used == 2) sh_free(g_pr[p].vs); if (g_pr[p].fs && g_sh[g_pr[p].fs].used == 2) sh_free(g_pr[p].fs); }
static void WINAPI g_glAttachShader(unsigned p, unsigned s) { if (p < PR_MAX && s < SH_MAX) { if (g_sh[s].frag) g_pr[p].fs = s; else g_pr[p].vs = s; } }
static void WINAPI g_glDetachShader(unsigned p, unsigned s) { (void)p; (void)s; }
static void WINAPI g_glBindAttribLocation(unsigned p, unsigned loc, const char *n) { int i; if (p >= PR_MAX || loc >= AT_MAX) return; for (i = 0; i < g_pr[p].nbind; i++) if (!lstrcmpA(g_pr[p].bind[i].n, n)) { g_pr[p].bind[i].loc = loc; return; } if (g_pr[p].nbind < AT_MAX) { lstrcpynA(g_pr[p].bind[g_pr[p].nbind].n, n, 40); g_pr[p].bind[g_pr[p].nbind++].loc = loc; } }
static int WINAPI g_glGetAttribLocation(unsigned p, const char *n) { return p < PR_MAX ? attr_loc(p, n) : -1; }
static void WINAPI g_glLinkProgram(unsigned p) { if (p && p < PR_MAX) { unsigned k; g_pr[p].linked = link_program(p); g_pr[p].serial++; for (k = 0; k < 2; k++) { unsigned s = k ? g_pr[p].fs : g_pr[p].vs; if (s && g_sh[s].used == 2 && g_pr[p].linked) sh_free(s); } } }
static void WINAPI g_glGetProgramiv(unsigned p, GLenum n, int *v) { *v = 0; if (p >= PR_MAX) return; if (n == 0x8B82 || n == 0x8B83) *v = g_pr[p].linked; else if (n == 0x8B85) *v = 2; else if (n == 0x8B86) *v = g_pr[p].nu; }
static void WINAPI g_glUseProgram(unsigned p) { if (p >= PR_MAX) return; if (!p && g_prog && g_ap.set) { int i; GLU(glDisable, GLT_TEXTURE_2D); GLU(glDisable, 0x0BC0); if (g_ap.disc) disc_unit1(0); if (g_ap.texa) env_mode(0, 0); for (i = 0; i < 3; i++) if (g_ap.cs[i]) GLU(glDisableClientState, i == 0 ? 0x8074 : i == 1 ? 0x8076 : 0x8078); GLU(glMatrixMode, 0x1702); GL0(glLoadIdentity); GLU(glMatrixMode, 0x1700); g_ap.set = 0; } g_prog = p; }
static int WINAPI g_glGetUniformLocation(unsigned p, const char *n) { return p < PR_MAX ? uni_find(p, n) : -1; }
static void setu(int l, const float *v, int n) { UNI *u; if (!g_prog || l < 0 || l >= g_pr[g_prog].nu) return; u = &g_pr[g_prog].u[l]; if (memcmp(u->v, v, n * 4)) { CopyMemory(u->v, v, n * 4); g_pr[g_prog].serial++; } }
static void setui(int l, const int *v, int n) { float f[4]; int i; for (i = 0; i < n; i++) f[i] = (float)v[i]; setu(l, f, n); }
static void WINAPI g_glUniform1f(int l, float a) { setu(l, &a, 1); }
static void WINAPI g_glUniform2f(int l, float a, float b) { float v[2] = { a, b }; setu(l, v, 2); }
static void WINAPI g_glUniform3f(int l, float a, float b, float c) { float v[3] = { a, b, c }; setu(l, v, 3); }
static void WINAPI g_glUniform4f(int l, float a, float b, float c, float d) { float v[4] = { a, b, c, d }; setu(l, v, 4); }
static void WINAPI g_glUniform1i(int l, int a) { setui(l, &a, 1); }
static void WINAPI g_glUniform2i(int l, int a, int b) { int v[2] = { a, b }; setui(l, v, 2); }
static void WINAPI g_glUniform3i(int l, int a, int b, int c) { int v[3] = { a, b, c }; setui(l, v, 3); }
static void WINAPI g_glUniform4i(int l, int a, int b, int c, int d) { int v[4] = { a, b, c, d }; setui(l, v, 4); }
#define UV(n) static void WINAPI g_glUniform##n##fv(int l, int c, const float *v) { if (c > 0) setu(l, v, n * c > 16 ? 16 : n * c); } static void WINAPI g_glUniform##n##iv(int l, int c, const int *v) { if (c > 0) setui(l, v, n); }
UV(1) UV(2) UV(3) UV(4)
static void WINAPI g_glUniformMatrix4fv(int l, int c, GLubyte t, const float *v) { float m[16]; int i; if (c < 1) return; if (t) { for (i = 0; i < 16; i++) m[i] = v[(i & 3) * 4 + (i >> 2)]; v = m; } setu(l, v, 16); }
static void WINAPI g_glUniformMatrix3fv(int l, int c, GLubyte t, const float *v) { (void)t; if (c > 0) setu(l, v, 9); }
static void WINAPI g_glUniformMatrix2fv(int l, int c, GLubyte t, const float *v) { (void)t; if (c > 0) setu(l, v, 4); }
static void WINAPI g_glGetUniformfv(unsigned p, int l, float *v) { if (p < PR_MAX && l >= 0 && l < g_pr[p].nu) CopyMemory(v, g_pr[p].u[l].v, 16); }
static void WINAPI g_glGetUniformiv(unsigned p, int l, int *v) { if (p < PR_MAX && l >= 0 && l < g_pr[p].nu) *v = (int)g_pr[p].u[l].v[0]; }
static void WINAPI g_glEnableVertexAttribArray(unsigned i) { if (i < AT_MAX) g_at[i].en = 1; }
static void WINAPI g_glDisableVertexAttribArray(unsigned i) { if (i < AT_MAX) g_at[i].en = 0; }
static void WINAPI g_glVertexAttribPointer(unsigned i, int size, GLenum type, GLubyte norm, int stride, const void *p) { if (i >= AT_MAX) return; g_at[i].size = size; g_at[i].type = type; g_at[i].norm = norm; g_at[i].stride = stride; g_at[i].p = p; g_at[i].buf = g_abuf; }
static void WINAPI g_glVertexAttrib4f(unsigned i, float a, float b, float c, float d) { if (i < AT_MAX) { g_at[i].cur[0] = a; g_at[i].cur[1] = b; g_at[i].cur[2] = c; g_at[i].cur[3] = d; } }
static void WINAPI g_glVertexAttrib4fv(unsigned i, const float *v) { g_glVertexAttrib4f(i, v[0], v[1], v[2], v[3]); }
static void WINAPI g_glBindBuffer(GLenum t, unsigned b) { if (t == 0x8892) { g_abuf = b; g_ap.buf = b; } if (real_bindbuf()) real_bindbuf()(t, b); }
static GLubyte WINAPI g_glIsProgram(unsigned p) { return p && p < PR_MAX && g_pr[p].used; }
static GLubyte WINAPI g_glIsShader(unsigned p) { return p && p < SH_MAX && g_sh[p].used; }

/* the rest of the OpenGL 2.0 set: loaders such as GLEW want every name before they call it 2.0. They do nothing, are logged once, and
 * remove their arguments (n = argument bytes) */
void __cdecl stub_note(const char *n) __attribute__((used)); void __cdecl stub_note(const char *n) { static LONG k; if (InterlockedIncrement(&k) <= 30) lprintf("NOT IMPLEMENTED: %s called\r\n", n); }
#define STUB(name, n) static const char N_##name[] __attribute__((used)) = #name; __asm__(".text\n_s_" #name ":\n pushl $_N_" #name "\n call _stub_note\n addl $4,%esp\n xorl %eax,%eax\n ret $" #n "\n"); extern void s_##name(void);
#define STUBS(S) S(glBlendEquationSeparate, 8) S(glDrawBuffers, 8) S(glStencilOpSeparate, 16) S(glStencilFuncSeparate, 16) S(glStencilMaskSeparate, 8) S(glGetActiveAttrib, 28) S(glGetActiveUniform, 28) S(glGetAttachedShaders, 16) \
    S(glGetVertexAttribdv, 12) S(glGetVertexAttribfv, 12) S(glGetVertexAttribiv, 12) S(glGetVertexAttribPointerv, 12) S(glValidateProgram, 4) \
    S(glVertexAttrib1d, 12) S(glVertexAttrib1dv, 8) S(glVertexAttrib1f, 8) S(glVertexAttrib1fv, 8) S(glVertexAttrib1s, 8) S(glVertexAttrib1sv, 8) S(glVertexAttrib2d, 20) S(glVertexAttrib2dv, 8) S(glVertexAttrib2f, 12) S(glVertexAttrib2fv, 8) S(glVertexAttrib2s, 12) S(glVertexAttrib2sv, 8) \
    S(glVertexAttrib3d, 28) S(glVertexAttrib3dv, 8) S(glVertexAttrib3f, 16) S(glVertexAttrib3fv, 8) S(glVertexAttrib3s, 16) S(glVertexAttrib3sv, 8) S(glVertexAttrib4Nbv, 8) S(glVertexAttrib4Niv, 8) S(glVertexAttrib4Nsv, 8) S(glVertexAttrib4Nub, 20) S(glVertexAttrib4Nubv, 8) S(glVertexAttrib4Nuiv, 8) S(glVertexAttrib4Nusv, 8) \
    S(glVertexAttrib4bv, 8) S(glVertexAttrib4d, 36) S(glVertexAttrib4dv, 8) S(glVertexAttrib4iv, 8) S(glVertexAttrib4s, 20) S(glVertexAttrib4sv, 8) S(glVertexAttrib4ubv, 8) S(glVertexAttrib4uiv, 8) S(glVertexAttrib4usv, 8)
STUBS(STUB)
static const struct { const char *n; void *f; } GLSL_FN[] = {
#define X(n) { #n, (void *)g_##n },
    X(glCreateShader) X(glShaderSource) X(glCompileShader) X(glDeleteShader) X(glGetShaderiv) X(glGetShaderSource) X(glCreateProgram) X(glDeleteProgram) X(glAttachShader) X(glDetachShader) X(glBindAttribLocation) X(glGetAttribLocation)
    X(glLinkProgram) X(glGetProgramiv) X(glUseProgram) X(glGetUniformLocation) X(glUniform1f) X(glUniform2f) X(glUniform3f) X(glUniform4f) X(glUniform1i) X(glUniform2i) X(glUniform3i) X(glUniform4i)
    X(glUniform1fv) X(glUniform2fv) X(glUniform3fv) X(glUniform4fv) X(glUniform1iv) X(glUniform2iv) X(glUniform3iv) X(glUniform4iv) X(glUniformMatrix4fv) X(glUniformMatrix3fv) X(glUniformMatrix2fv) X(glGetUniformfv) X(glGetUniformiv)
    X(glEnableVertexAttribArray) X(glDisableVertexAttribArray) X(glVertexAttribPointer) X(glVertexAttrib4f) X(glVertexAttrib4fv) X(glBindBuffer) X(glIsProgram) X(glIsShader)
#undef X
    { "glGetShaderInfoLog", (void *)g_info }, { "glGetProgramInfoLog", (void *)g_info }, { "glBindBufferARB", (void *)g_glBindBuffer },
#define X(n, b) { #n, (void *)s_##n },
    STUBS(X)
#undef X
};
static void *glsl_proc(const char *name)
{
    int i; char a[80]; void *f; typedef PROC (WINAPI *T)(LPCSTR);
    if ((ULONG_PTR)name <= 0xFFFF || !glsl_mode()) return NULL;
    for (i = 0; i < (int)(sizeof GLSL_FN / sizeof GLSL_FN[0]); i++) if (!lstrcmpA(GLSL_FN[i].n, name)) return GLSL_FN[i].f;
    if (lstrlenA(name) > 70 || (f = (void *)REAL(T, OGL_wglGetProcAddress)(name)) != NULL) return NULL;        /* the driver's own */
    for (i = 0; i < 2; i++) { lstrcpyA(a, name); lstrcatA(a, i ? "EXT" : "ARB"); if ((f = (void *)REAL(T, OGL_wglGetProcAddress)(a)) != NULL) return f; }       /* a core name the driver has as an extension */
    return NULL;
}
void WINAPI glGetIntegerv(GLenum p, int *v)
{
    if (g_fbo > 0 && v) { if (p == 0x8CA6) { *v = g_cur_fb; return; } if (p == 0x8CA7) { *v = g_rb_bound; return; } }
    if (g_glsl > 0 && v) { if (p == 0x8869) { *v = AT_MAX; return; } if (p == 0x8872 || p == 0x8B4D) { *v = 6; return; } if (p == 0x8B8D) { *v = g_prog; return; } if (p == 0x8894) { *v = g_abuf; return; } }
    REAL(P_IV, OGL_glGetIntegerv)(p, v);
}
