/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * ogl_gl32.c - an "OpenGL 3.2" for ANGLE (Chromium's graphics adapter) on an OpenGL 1.3 driver. Part of gfxogl.c.
 *
 * ANGLE's OpenGL backend refuses anything below 3.2, but with a compatibility context that lacks texture_swizzle and
 * sampler_objects it offers its program only OpenGL ES 2.0 - and then asks for some 80 functions. Chromium, with its page
 * contents painted by the processor, draws a frame with a few dozen textured rectangles and tiny shaders. So nothing here is a
 * general 3.2: the version is a claim, the functions are those ANGLE uses for ES 2.0.
 *   - buffers live in system memory; vertex shaders are run here, by a small GLSL evaluator (some dozen corners per frame);
 *   - a fragment shader is not translated but asked: run with test texels it shows its matrix colour = A x texels + b, and which
 *     texture coordinate belongs to a corner. One texture and a diagonal A: the fixed functions. Three planes (video):
 *     ATI_fragment_shader. What depends on the pixel's place (rounded corners, circles) becomes a mask texture, kept and reused;
 *   - textures get the next power-of-two size; framebuffer objects draw in the back buffer and are copied into their texture.
 * ANGLE asks wglGetProcAddress first for every name, OpenGL 1.1's too, so only that is taken over; other programs see nothing of
 * this. Shaders the evaluator does not know are logged with their text and drawn as plain colour x texture.
 */
#define EVMAX 16
typedef struct { BYTE n, c; float f[EVMAX]; } VAL;                                 /* n components in all, c columns (matrix) or 1 */
enum { N_NUM = 1, N_VAR, N_SWZ, N_IDX, N_ADD, N_SUB, N_MUL, N_DIV, N_NEG, N_NOT, N_LT, N_GT, N_LE, N_GE, N_EQ, N_NE, N_AND, N_OR, N_SEL, N_CTOR, N_CALL, N_SET,
       S_SEQ, S_IF, S_DISCARD, S_FOR, S_RET, N_UCALL };
typedef struct { BYTE op, a, b, swn; BYTE sw[4]; short l, r, x, next; float num; } NODE;        /* a, b: type (n, c) of a constructor / function number */
typedef struct { char n[48]; BYTE cn, cc, kind, cnt; short at; } VAR;               /* kind: 0 local, 1 uniform, 2 in, 3 out, 4 sampler, 5 gl_Position, 6 gl_FragCoord */
#define NDMAX 1400
#define VRMAX 96
#define STORE 640
typedef struct { char n[48]; short root, np, par[8], ret; } UFN;
typedef struct { NODE nd[NDMAX]; VAR v[VRMAX]; float st[STORE]; UFN fn[24]; int nfn, cur, nnd, nv, nst, root, bad; void *jc, *jd; int jn; } CODE;       /* jc, jd: ogl_jit.c */
typedef struct { int ret, fwm, fwk; float fw[3][4][4]; int noclamp, discard, ntex; float tc[8][2]; BYTE seen[8]; float tv[8][4]; DWORD sig; int quad, qx, qy; } EVC;                             /* one run: what texture() returns, what it was asked */

/* ------------------------------------------------------------------ GLSL reader */
typedef struct { const char *p; CODE *c; char w[48]; int k; } LEX;                 /* k: 0 end, 1 word, 2 number, else the character(s) */
static float sqrt_f(float x) { __asm__("fsqrt" : "+t"(x)); return x; }
static float floor_f(float x) { int i = (int)x; return (float)(i > x ? i - 1 : i); }
static void lx(LEX *x)
{
    const char *p = x->p; int n = 0;
    for (;;) { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++; if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; continue; } if (*p == '#') { while (*p && *p != '\n') p++; continue; } break; }
    if (!*p) { x->k = 0; x->p = p; return; }
    if ((*p >= '0' && *p <= '9') || (*p == '.' && p[1] >= '0' && p[1] <= '9')) {
        double v = 0, d = 1; int e = 0, es = 1;
        while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
        if (*p == '.') { p++; while (*p >= '0' && *p <= '9') { d /= 10; v += (*p++ - '0') * d; } }
        if (*p == 'e' || *p == 'E') { p++; if (*p == '-') { es = -1; p++; } else if (*p == '+') p++; while (*p >= '0' && *p <= '9') e = e * 10 + (*p++ - '0'); while (e--) v = es > 0 ? v * 10 : v / 10; }
        if (*p == 'u' || *p == 'f') p++;
        *(float *)x->w = (float)v; x->k = 2; x->p = p; return;
    }
    if (idc(*p)) { while (idc(*p)) { if (n < 47) x->w[n++] = *p; p++; } x->w[n] = 0; x->k = 1; x->p = p; return; }
    x->k = *p++;
    if ((x->k == '=' || x->k == '<' || x->k == '>' || x->k == '!' || x->k == '+' || x->k == '-' || x->k == '*' || x->k == '/') && *p == '=') { x->k |= 0x100; p++; }
    else if ((x->k == '+' || x->k == '-') && *p == x->k) { x->k |= 0x200; p++; }
    else if ((x->k == '&' && *p == '&') || (x->k == '|' && *p == '|')) { x->k |= 0x100; p++; }
    x->p = p;
}
static int isw(LEX *x, const char *w) { return x->k == 1 && !lstrcmpA(x->w, w); }
static int nn(LEX *x, int op, int l, int r) { CODE *c = x->c; NODE *n; if (c->nnd >= NDMAX) { c->bad = 1; return 0; } n = &c->nd[c->nnd]; ZeroMemory(n, sizeof *n); n->op = op; n->l = l; n->r = r; n->x = n->next = -1; return c->nnd++; }
static int typ(const char *w, BYTE *n, BYTE *c)
{
    static const struct { const char *w; BYTE n, c; } T[] = { {"float",1,1},{"int",1,1},{"uint",1,1},{"bool",1,1},{"vec2",2,1},{"vec3",3,1},{"vec4",4,1},{"ivec2",2,1},{"ivec3",3,1},{"ivec4",4,1},{"bvec2",2,1},{"bvec3",3,1},{"bvec4",4,1},{"mat2",4,2},{"mat3",9,3},{"mat4",16,4},{"mat3x2",6,3} };
    int i; for (i = 0; i < (int)(sizeof T / sizeof T[0]); i++) if (!lstrcmpA(w, T[i].w)) { *n = T[i].n; *c = T[i].c; return 1; }
    return 0;
}
static const char *const FN[] = { "texture", "texture2D", "clamp", "max", "min", "length", "dot", "mix", "abs", "sqrt", "floor", "fract", "step", "smoothstep", "sign", "inversesqrt", "normalize", "distance", "mod", "saturate", "ceil", "pow", "fwidth", "dFdx", "dFdy", "exp2", "lessThan", "greaterThan", "lessThanEqual", "greaterThanEqual", "equal", "notEqual", "any", "all", "not", "transpose" };
enum { F_TEX, F_TEX2, F_CLAMP, F_MAX, F_MIN, F_LEN, F_DOT, F_MIX, F_ABS, F_SQRT, F_FLOOR, F_FRACT, F_STEP, F_SMOOTH, F_SIGN, F_ISQRT, F_NORM, F_DIST, F_MOD, F_SAT, F_CEIL, F_POW, F_FWIDTH, F_DFDX, F_DFDY, F_EXP2, F_LT, F_GT, F_LE, F_GE, F_EQ, F_NE, F_ANY, F_ALL, F_NOT, F_TRANS, F_N };
static int vfind(CODE *c, const char *n) { int i; for (i = c->nv - 1; i >= 0; i--) if (!lstrcmpA(c->v[i].n, n)) return i; return -1; }
static int vnew(CODE *c, const char *n, int cn, int cc, int kind, int cnt)
{
    VAR *v; if (c->nv >= VRMAX || c->nst + cn * cnt > STORE) { c->bad = 1; return 0; }
    v = &c->v[c->nv]; lstrcpynA(v->n, n, 48); v->cn = cn; v->cc = cc; v->kind = kind; v->cnt = cnt; v->at = c->nst; c->nst += cn * cnt; return c->nv++;
}
static int ex(LEX *x, int lvl);
static int prim(LEX *x)
{
    CODE *c = x->c; int n = 0, i; BYTE tn, tc;
    if (x->k == 2) { n = nn(x, N_NUM, -1, -1); c->nd[n].num = *(float *)x->w; lx(x); }
    else if (x->k == '(') { lx(x); n = ex(x, 0); if (x->k != ')') c->bad = 2; lx(x); }
    else if (x->k == ('+' | 0x200) || x->k == ('-' | 0x200)) { int op = (x->k & 255) == '+' ? N_ADD : N_SUB, l, one; lx(x); l = prim(x); one = nn(x, N_NUM, -1, -1); c->nd[one].num = 1; return nn(x, N_SET, l, nn(x, op, l, one)); }
    else if (x->k == '-') { lx(x); n = nn(x, N_NEG, prim(x), -1); return n; }
    else if (x->k == '+') { lx(x); return prim(x); }
    else if (x->k == '!') { lx(x); n = nn(x, N_NOT, prim(x), -1); return n; }
    else if (x->k == 1) {
        char w[48]; lstrcpyA(w, x->w); lx(x);
        if (!lstrcmpA(w, "true") || !lstrcmpA(w, "false")) { n = nn(x, N_NUM, -1, -1); c->nd[n].num = w[0] == 't'; }
        else if (x->k == '(') {
            int last = -1, isT = typ(w, &tn, &tc), u = -1; if (!isT) for (i = 0; i < c->nfn; i++) if (!lstrcmpA(c->fn[i].n, w)) u = i;
            n = nn(x, isT ? N_CTOR : u >= 0 ? N_UCALL : N_CALL, -1, -1);
            if (isT) { c->nd[n].a = tn; c->nd[n].b = tc; } else if (u >= 0) c->nd[n].a = u; else { for (i = 0; i < F_N; i++) if (!lstrcmpA(FN[i], w)) break; if (i == F_N) { c->bad = 3; lprintf("gl32: unknown function %s\r\n", w); } c->nd[n].a = i; }
            lx(x);
            while (x->k && x->k != ')') { int a = nn(x, S_SEQ, ex(x, 0), -1); if (last < 0) c->nd[n].l = a; else c->nd[last].next = a; last = a; if (x->k == ',') lx(x); else break; }
            if (x->k != ')') c->bad = 4;
            lx(x);
        } else { i = vfind(c, w); if (i < 0) { c->bad = 5; lprintf("gl32: unknown name %s\r\n", w); i = 0; } n = nn(x, N_VAR, -1, -1); c->nd[n].x = i; }
    } else { c->bad = 6; lx(x); return 0; }
    while (x->k == '.' || x->k == '[') {
        if (x->k == '.') { int m; lx(x); m = nn(x, N_SWZ, n, -1); for (i = 0; i < 4 && x->w[i]; i++) { char q = x->w[i]; c->nd[m].sw[i] = q == 'x' || q == 'r' || q == 's' ? 0 : q == 'y' || q == 'g' || q == 't' ? 1 : q == 'z' || q == 'b' || q == 'p' ? 2 : 3; } c->nd[m].swn = i; n = m; lx(x); }
        else { lx(x); i = ex(x, 0); n = nn(x, N_IDX, n, i); if (x->k != ']') c->bad = 7; lx(x); }
    }
    return n;
}
static int ex(LEX *x, int lvl)                             /* 0 assignment, 1 ?:, 2 ||, 3 &&, 4 ==, 5 <, 6 +, 7 *, 8 primary */
{
    int l, op; if (lvl == 8) return prim(x);
    l = ex(x, lvl + 1);
    for (;;) {
        int k = x->k; op = 0;
        if (lvl == 0) {
            if (k == '=') { lx(x); return nn(x, N_SET, l, ex(x, 0)); }
            op = k == ('+' | 0x100) ? N_ADD : k == ('-' | 0x100) ? N_SUB : k == ('*' | 0x100) ? N_MUL : k == ('/' | 0x100) ? N_DIV : 0;
            if (!op) return l;
            lx(x); { int r = ex(x, 0); return nn(x, N_SET, l, nn(x, op, l, r)); }
        }
        if (lvl == 1) { int a, b, m; if (k != '?') return l; lx(x); a = ex(x, 1); if (x->k != ':') x->c->bad = 8; lx(x); b = ex(x, 1); m = nn(x, N_SEL, l, a); x->c->nd[m].x = b; return m; }
        if (lvl == 2 && k == ('|' | 0x100)) op = N_OR; else if (lvl == 3 && k == ('&' | 0x100)) op = N_AND;
        else if (lvl == 4) op = k == ('=' | 0x100) ? N_EQ : k == ('!' | 0x100) ? N_NE : 0;
        else if (lvl == 5) op = k == '<' ? N_LT : k == '>' ? N_GT : k == ('<' | 0x100) ? N_LE : k == ('>' | 0x100) ? N_GE : 0;
        else if (lvl == 6) op = k == '+' ? N_ADD : k == '-' ? N_SUB : 0; else if (lvl == 7) op = k == '*' ? N_MUL : k == '/' ? N_DIV : 0;
        if (!op) return l;
        lx(x); { int r = ex(x, lvl + 1); l = nn(x, op, l, r); }
    }
}
static int qualifier(LEX *x) { return isw(x, "const") || isw(x, "highp") || isw(x, "mediump") || isw(x, "lowp") || isw(x, "flat") || isw(x, "smooth") || isw(x, "noperspective"); }
static int stmt(LEX *x)
{
    CODE *c = x->c; BYTE tn, tc; int s, last = -1;
    if (c->bad) return -1;
    if (x->k == '{') { lx(x); s = nn(x, S_SEQ, -1, -1); while (x->k && x->k != '}' && !c->bad) { int a = stmt(x), b; if (a < 0) continue; b = nn(x, S_SEQ, a, -1); if (last < 0) c->nd[s].l = b; else c->nd[last].next = b; last = b; } lx(x); c->nd[s].a = 1; return s; }
    if (x->k == ';') { lx(x); return -1; }
    if (isw(x, "if")) { int q, a, b = -1; lx(x); if (x->k != '(') c->bad = 9; lx(x); q = ex(x, 0); if (x->k != ')') c->bad = 9; lx(x); a = stmt(x); if (isw(x, "else")) { lx(x); b = stmt(x); } s = nn(x, S_IF, q, a); c->nd[s].x = b; return s; }
    if (isw(x, "discard")) { lx(x); lx(x); return nn(x, S_DISCARD, -1, -1); }
    if (isw(x, "return")) { lx(x); s = nn(x, S_RET, -1, -1); c->nd[s].a = c->cur < 0 ? 255 : c->cur; if (x->k != ';') c->nd[s].l = ex(x, 0); if (x->k != ';') c->bad = 10; lx(x); return s; }
    if (isw(x, "for")) {                                    /* for (start; condition; step) body: l, r, next, x */
        int a, q, st, b; lx(x); if (x->k != '(') c->bad = 11; lx(x); a = stmt(x); q = ex(x, 0); if (x->k != ';') c->bad = 11; lx(x); st = ex(x, 0);
        if (x->k == ('+' | 0x200) || x->k == ('-' | 0x200)) { int op = (x->k & 255) == '+' ? N_ADD : N_SUB, one = nn(x, N_NUM, -1, -1); c->nd[one].num = 1; st = nn(x, N_SET, st, nn(x, op, st, one)); lx(x); }
        if (x->k != ')') c->bad = 11; lx(x); b = stmt(x); s = nn(x, S_FOR, a, q); c->nd[s].x = b; c->nd[s].next = st; return s; }
    if (isw(x, "while") || isw(x, "do") || isw(x, "break") || isw(x, "continue")) { c->bad = 11; return -1; }
    while (qualifier(x)) lx(x);
    if (x->k == 1 && typ(x->w, &tn, &tc)) {
        const char *p = x->p; while (*p == ' ') p++;
        if (*p != '(') { int v; lx(x); v = vnew(c, x->w, tn, tc, 0, 1); lx(x); s = -1; if (x->k == '=') { int l = nn(x, N_VAR, -1, -1); char q = c->v[v].n[0]; c->nd[l].x = v; c->v[v].n[0] = 0; lx(x); s = nn(x, N_SET, l, ex(x, 0)); c->v[v].n[0] = q; }   /* "vec2 a = a;": the older a */ if (x->k != ';') c->bad = 12; lx(x); return s; }
    }
    s = ex(x, 0); if (x->k != ';') c->bad = 13; lx(x); return s;
}
static CODE *compile(const char *src, int frag)
{
    CODE *c = (CODE *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *c); LEX x; BYTE tn, tc; if (!c) return NULL;
    x.p = src; x.c = c; c->cur = -1; c->root = -1; vnew(c, frag ? "gl_FragCoord" : "gl_Position", 4, 1, frag ? 6 : 5, 1); if (frag) { vnew(c, "gl_FragColor", 4, 1, 3, 1); } else vnew(c, "gl_PointSize", 1, 1, 0, 1);
    lx(&x);
    while (x.k && !c->bad) {
        int kind = -1;
        while (qualifier(&x)) lx(&x);
        if (isw(&x, "uniform")) kind = 1; else if (isw(&x, "in") || isw(&x, "attribute") || (frag && isw(&x, "varying"))) kind = 2; else if (isw(&x, "out") || isw(&x, "varying")) kind = 3;
        if (kind > 0) {
            lx(&x); while (qualifier(&x)) lx(&x);
            if (x.k == 1 && !lstrcmpA(x.w, "sampler2D")) { tn = tc = 1; kind = 4; } else if (x.k != 1 || !typ(x.w, &tn, &tc)) { lprintf("gl32: unknown type %s\r\n", x.w); c->bad = 14; break; }
            lx(&x); { int v = vnew(c, x.w, tn, tc, kind, 1); lx(&x); if (x.k == '[') { lx(&x); if (x.k == 2) { int k = (int)*(float *)x.w; c->nst += tn * (k - 1); if (c->nst > STORE) c->bad = 1; else c->v[v].cnt = k; } lx(&x); lx(&x); } }
            if (x.k != ';') { c->bad = 15; } lx(&x); continue;
        }
        if (isw(&x, "precision")) { while (x.k && x.k != ';') lx(&x); lx(&x); continue; }
        if (isw(&x, "void") || (x.k == 1 && typ(x.w, &tn, &tc))) {        /* main, or a function of its own */
            int isv = isw(&x, "void"); UFN *f; if (isv) tn = tc = 1; lx(&x); if (isv && isw(&x, "main")) { while (x.k && x.k != '{') lx(&x); c->root = stmt(&x); continue; }
            if (x.k != 1 || c->nfn >= 24) { c->bad = 16; break; }
            {   char nm[48]; int g; lstrcpyA(nm, x.w); lx(&x);
                if (!isv && x.k == ';') { vnew(c, nm, tn, tc, 0, 1); lx(&x); continue; }       /* a variable of the whole shader */
                if (x.k != '(') { c->bad = x.k == '=' ? 18 : 16; break; }
                for (g = 0; g < c->nfn; g++) if (!lstrcmpA(c->fn[g].n, nm)) break;             /* announced before? */
                f = &c->fn[g]; if (g == c->nfn) { c->nfn++; lstrcpyA(f->n, nm); f->root = -1; f->ret = isv ? -1 : vnew(c, "", tn, tc, 0, 1); } f->np = 0; c->cur = g; }
            lx(&x);
            while (x.k && x.k != ')' && !c->bad) { while (qualifier(&x) || isw(&x, "in")) lx(&x); if (isw(&x, "void")) { lx(&x); continue; } if (x.k != 1 || !typ(x.w, &tn, &tc) || f->np >= 8) { c->bad = 19; break; } lx(&x); f->par[f->np++] = vnew(c, x.w, tn, tc, 0, 1); lx(&x); if (x.k == ',') lx(&x); }
            lx(&x); if (x.k == ';') { lx(&x); continue; }       /* only announced */
            f->root = stmt(&x); c->cur = -1; continue;
        }
        lprintf("gl32: unexpected '%s' (%d) outside main\r\n", x.k == 1 ? x.w : "?", x.k); c->bad = 17;
    }
    return c;
}

/* ------------------------------------------------------------------ GLSL evaluator */
static void ev(CODE *c, int i, EVC *e, VAL *o); static void run(CODE *c, int i, EVC *e);
static float *lval(CODE *c, int i, EVC *e, int *n, BYTE *sw)           /* where an assignment goes: storage + component list */
{
    NODE *d = &c->nd[i]; int k; float *p;
    if (d->op == N_VAR) { VAR *v = &c->v[d->x]; *n = v->cn; for (k = 0; k < v->cn; k++) sw[k] = k; return c->st + v->at; }
    if (d->op == N_SWZ) { BYTE t[16]; int m; p = lval(c, d->l, e, &m, t); if (!p) return NULL; { BYTE u[4]; for (k = 0; k < d->swn; k++) u[k] = t[d->sw[k]]; for (k = 0; k < d->swn; k++) sw[k] = u[k]; } *n = d->swn; return p; }
    if (d->op == N_IDX) { VAL q; NODE *b = &c->nd[d->l]; ev(c, d->r, e, &q); if (b->op == N_VAR) { VAR *v = &c->v[b->x]; int j = (int)q.f[0]; if (v->cnt > 1) { if (j < 0 || j >= v->cnt) j = 0; *n = v->cn; for (k = 0; k < v->cn; k++) sw[k] = k; return c->st + v->at + j * v->cn; } if (v->cc > 1) { int r = v->cn / v->cc; *n = r; for (k = 0; k < r; k++) sw[k] = k + j * r; return c->st + v->at; } *n = 1; sw[0] = j & 3; return c->st + v->at; } }
    return NULL;
}
static void ev(CODE *c, int i, EVC *e, VAL *o)
{
    NODE *d = &c->nd[i]; VAL a, b; int k, n; float *p; BYTE sw[16];
    o->n = o->c = 1; o->f[0] = 0;
    if (i < 0) return;
    switch (d->op) {
    case N_NUM: o->f[0] = d->num; return;
    case N_VAR: { VAR *v = &c->v[d->x]; o->n = v->cn; o->c = v->cc; for (k = 0; k < v->cn; k++) o->f[k] = c->st[v->at + k]; return; }
    case N_SWZ: ev(c, d->l, e, &a); o->n = d->swn; for (k = 0; k < d->swn; k++) o->f[k] = a.f[d->sw[k]]; return;
    case N_IDX: if ((p = lval(c, i, e, &n, sw)) != NULL) { o->n = n; for (k = 0; k < n; k++) o->f[k] = p[sw[k]]; } else { ev(c, d->l, e, &a); ev(c, d->r, e, &b); if (a.c > 1) { int r = a.n / a.c; o->n = r; for (k = 0; k < r; k++) o->f[k] = a.f[((int)b.f[0] * r + k) & 15]; } else o->f[0] = a.f[(int)b.f[0] & 3]; } return;
    case N_NEG: ev(c, d->l, e, o); for (k = 0; k < o->n; k++) o->f[k] = -o->f[k]; return;
    case N_NOT: ev(c, d->l, e, o); o->f[0] = o->f[0] == 0; return;
    case N_SEL: ev(c, d->l, e, &a); ev(c, a.f[0] != 0 ? d->r : d->x, e, o); return;
    case N_AND: ev(c, d->l, e, &a); if (a.f[0] != 0) { ev(c, d->r, e, &a); o->f[0] = a.f[0] != 0; } return;
    case N_OR: ev(c, d->l, e, &a); if (a.f[0] == 0) ev(c, d->r, e, &a); o->f[0] = a.f[0] != 0; return;
    case N_SET: ev(c, d->r, e, o); if ((p = lval(c, d->l, e, &n, sw)) != NULL) for (k = 0; k < n; k++) p[sw[k]] = o->n == 1 ? o->f[0] : o->f[k]; return;
    case N_CTOR: {
        int m = 0, s; o->n = d->a; o->c = d->b;
        if (d->b > 1) {                                   /* matrix from a matrix (corner), from one number (diagonal), or from numbers */
            int R = d->a / d->b; ev(c, c->nd[d->l].l, e, &a);
            if (c->nd[d->l].next < 0 && a.c > 1) { int r2 = a.n / a.c, x, y; for (x = 0; x < d->b; x++) for (y = 0; y < R; y++) o->f[x * R + y] = x < a.c && y < r2 ? a.f[x * r2 + y] : x == y; return; }
            if (c->nd[d->l].next < 0 && a.n == 1) { for (k = 0; k < d->a; k++) o->f[k] = k / R == k % R ? a.f[0] : 0; return; }
        }
        for (s = d->l; s >= 0 && m < d->a; s = c->nd[s].next) { ev(c, c->nd[s].l, e, &a); if (s == d->l && c->nd[s].next < 0 && a.n == 1) { for (; m < d->a; m++) o->f[m] = a.f[0]; break; } for (k = 0; k < a.n && m < d->a; k++) o->f[m++] = a.f[k]; }
        for (; m < d->a; m++) o->f[m] = 0;
        return; }
    case N_UCALL: {
        UFN *f = &c->fn[d->a]; VAL g[8]; int s, m = 0, q; for (s = d->l; s >= 0 && m < 8; s = c->nd[s].next) ev(c, c->nd[s].l, e, &g[m++]);
        for (q = 0; q < m && q < f->np; q++) { VAR *v = &c->v[f->par[q]]; for (k = 0; k < v->cn; k++) c->st[v->at + k] = g[q].f[k]; }
        run(c, f->root, e); e->ret = 0; if (f->ret >= 0) { VAR *v = &c->v[f->ret]; o->n = v->cn; o->c = v->cc; for (k = 0; k < v->cn; k++) o->f[k] = c->st[v->at + k]; } return; }
    case N_CALL: {
        VAL g[3]; int s, m = 0; ZeroMemory(g, sizeof g);
        if (d->a == F_TEX || d->a == F_TEX2) {
            NODE *q = &c->nd[c->nd[d->l].l]; int u = 0; if (q->op == N_VAR && c->v[q->x].kind == 4) u = (int)c->st[c->v[q->x].at]; ev(c, c->nd[c->nd[d->l].next].l, e, &a);
            u &= 7; e->tc[u][0] = a.f[0]; e->tc[u][1] = a.f[1]; if (!e->seen[u]) { e->seen[u] = 1; e->ntex++; } o->n = 4; for (k = 0; k < 4; k++) o->f[k] = e->tv[u][k]; return; }
        for (s = d->l; s >= 0 && m < 3; s = c->nd[s].next) ev(c, c->nd[s].l, e, &g[m++]);
        n = g[0].n; if (m > 1 && g[1].n > n) n = g[1].n; if (m > 2 && g[2].n > n) n = g[2].n;
        for (s = 0; s < m; s++) if (g[s].n == 1) for (k = 1; k < n; k++) g[s].f[k] = g[s].f[0];
        o->n = n;
#define EACH(E) for (k = 0; k < n; k++) { float X = g[0].f[k], Y = g[1].f[k], Z = g[2].f[k]; (void)X; (void)Y; (void)Z; o->f[k] = (E); } return
        switch (d->a) {
        case F_CLAMP: if (e->noclamp && n <= 2) { *o = g[0]; return; } EACH(X < Y ? Y : X > Z ? Z : X);
        case F_SAT: EACH(X < 0 ? 0 : X > 1 ? 1 : X);
        case F_MAX: EACH(X > Y ? X : Y); case F_MIN: EACH(X < Y ? X : Y); case F_ABS: EACH(X < 0 ? -X : X);
        case F_MIX: EACH(X + (Y - X) * Z); case F_SQRT: EACH(X > 0 ? sqrt_f(X) : 0); case F_ISQRT: EACH(X > 0 ? 1 / sqrt_f(X) : 0);
        case F_FLOOR: EACH(floor_f(X)); case F_CEIL: EACH(-floor_f(-X)); case F_FRACT: EACH(X - floor_f(X)); case F_MOD: EACH(Y != 0 ? X - Y * floor_f(X / Y) : 0);
        case F_STEP: EACH(Y < X ? 0 : 1); case F_SIGN: EACH(X > 0 ? 1 : X < 0 ? -1 : 0);
        case F_SMOOTH: EACH((Z = Y == X ? (Z < X ? 0 : 1) : (Z - X) / (Y - X), Z = Z < 0 ? 0 : Z > 1 ? 1 : Z, Z * Z * (3 - 2 * Z)));
        case F_LT: EACH(X < Y); case F_GT: EACH(X > Y); case F_LE: EACH(X <= Y); case F_GE: EACH(X >= Y); case F_EQ: EACH(X == Y); case F_NE: EACH(X != Y); case F_NOT: EACH(X == 0);
        case F_ANY: case F_ALL: { int q = 0; for (k = 0; k < n; k++) q += g[0].f[k] != 0; o->n = 1; o->f[0] = d->a == F_ANY ? q > 0 : q == n; return; }
        case F_TRANS: { int R = g[0].n / g[0].c, x, y; o->c = R; for (x = 0; x < g[0].c; x++) for (y = 0; y < R; y++) o->f[y * g[0].c + x] = g[0].f[x * R + y]; return; }
        case F_FWIDTH: case F_DFDX: case F_DFDY: {             /* fwm 1..3: note the argument (pixel, right, above); 4: answer from the notes; 0: 1 */
            int q = e->fwk++; if (q > 3 || !e->fwm) { EACH(1); }
            if (e->fwm < 4) { for (k = 0; k < n && k < 4; k++) e->fw[e->fwm - 1][q][k] = g[0].f[k]; EACH(1); }
            for (k = 0; k < n && k < 4; k++) { float X = e->fw[1][q][k] - e->fw[0][q][k], Y = e->fw[2][q][k] - e->fw[0][q][k]; o->f[k] = d->a == F_DFDX ? X : d->a == F_DFDY ? Y : (X < 0 ? -X : X) + (Y < 0 ? -Y : Y); } return; }
        case F_LEN: case F_DOT: case F_DIST: case F_NORM: { float t = 0; for (k = 0; k < n; k++) { float X = g[0].f[k], Y = d->a == F_DOT ? g[1].f[k] : d->a == F_DIST ? (X -= g[1].f[k], X) : X; t += X * Y; } if (d->a != F_DOT) t = t > 0 ? sqrt_f(t) : 0; if (d->a == F_NORM) { EACH(t > 0 ? X / t : 0); } o->n = 1; o->f[0] = t; return; }
        default: EACH(X);
        } }
    }
    ev(c, d->l, e, &a); ev(c, d->r, e, &b);                /* two operands */
    if (d->op == N_MUL && (a.c > 1 || b.c > 1) && a.n > 1 && b.n > 1) {
        int x, y, z;
        if (a.c > 1 && b.c > 1) { int R = a.n / a.c, I = a.c; o->c = b.c; o->n = R * b.c; for (x = 0; x < b.c; x++) for (y = 0; y < R; y++) { float t = 0; for (z = 0; z < I; z++) t += a.f[z * R + y] * b.f[x * I + z]; o->f[x * R + y] = t; } return; }
        if (a.c > 1) { int R = a.n / a.c; o->n = R; for (y = 0; y < R; y++) { float t = 0; for (z = 0; z < a.c; z++) t += a.f[z * R + y] * b.f[z]; o->f[y] = t; } return; }
        { int R = b.n / b.c; o->n = b.c; for (x = 0; x < b.c; x++) { float t = 0; for (z = 0; z < R; z++) t += a.f[z] * b.f[x * R + z]; o->f[x] = t; } return; }
    }
    n = a.n > b.n ? a.n : b.n; if (a.n == 1) for (k = 1; k < n; k++) a.f[k] = a.f[0]; if (b.n == 1) for (k = 1; k < n; k++) b.f[k] = b.f[0];
    o->n = n; o->c = a.c > b.c ? a.c : b.c;
    switch (d->op) {
    case N_ADD: for (k = 0; k < n; k++) o->f[k] = a.f[k] + b.f[k]; return; case N_SUB: for (k = 0; k < n; k++) o->f[k] = a.f[k] - b.f[k]; return;
    case N_MUL: for (k = 0; k < n; k++) o->f[k] = a.f[k] * b.f[k]; return; case N_DIV: for (k = 0; k < n; k++) o->f[k] = b.f[k] != 0 ? a.f[k] / b.f[k] : 0; return;
    case N_EQ: case N_NE: { int q = 1; for (k = 0; k < n; k++) q &= a.f[k] == b.f[k]; o->n = o->c = 1; o->f[0] = (d->op == N_EQ) == q; return; }
    }
    o->n = o->c = 1; o->f[0] = d->op == N_LT ? a.f[0] < b.f[0] : d->op == N_GT ? a.f[0] > b.f[0] : d->op == N_LE ? a.f[0] <= b.f[0] : a.f[0] >= b.f[0];
}
static void run(CODE *c, int i, EVC *e)
{
    NODE *d; VAL t; if (i < 0 || e->discard || e->ret) return; d = &c->nd[i];
    if (d->op == S_SEQ) { int s; for (s = d->l; s >= 0; s = c->nd[s].next) run(c, c->nd[s].l, e); }
    else if (d->op == S_IF) { ev(c, d->l, e, &t); run(c, t.f[0] != 0 ? d->r : d->x, e); }
    else if (d->op == S_FOR) { int g = 0; run(c, d->l, e); for (; g < 128; g++) { ev(c, d->r, e, &t); if (t.f[0] == 0) break; run(c, d->x, e); { VAL u; ev(c, d->next, e, &u); } } }
    else if (d->op == S_RET) { if (d->l >= 0) { int f; ev(c, d->l, e, &t); f = d->a; if (f < c->nfn && c->fn[f].ret >= 0) { VAR *v = &c->v[c->fn[f].ret]; int k; for (k = 0; k < v->cn; k++) c->st[v->at + k] = t.n == 1 ? t.f[0] : t.f[k]; } } e->ret = 1; }
    else if (d->op == S_DISCARD) e->discard = 1; else ev(c, i, e, &t);
}
#include "ogl_jit.c"

/* ------------------------------------------------------------------ state */
#define GX_TEX 4096
#define GX_BUF 1024
#define GX_SH 512
#define GX_PR 256
#define GX_FB 256
typedef struct { BYTE used, frag, ok; char *src; CODE *c; } GSH;
typedef struct { BYTE used, linked, cov, rrect, nsamp, warned, grad; short dith; CODE *v, *f; unsigned vs, fs; struct { char n[48]; int loc; } bind[16]; int nbind; short vin[16], fin[16], fout_v[16], smp[4]; BYTE vloc[16], nsmp;       /* vloc: where the attributes are; smp: the textures a figure is drawn with (found when it is linked: names are slow to compare) */ int nvin, nfin; short outv; short un[VRMAX * 2]; int nun; DWORD lid, serial, uks, uk[2]; short u_rad, u_rect, u_flip; } GPR;
/* sh: a framebuffer's picture is kept at 1/2, 1/4, .. of its size (small(), below); pw, ph are what the driver has, PW, PH in the program's pixels */
#define PW(t) ((int)x_tx[t].pw << x_tx[t].sh)
#define PH(t) ((int)x_tx[t].ph << x_tx[t].sh)
#define SW(t) ((x_tx[t].w + (1 << x_tx[t].sh) - 1) >> x_tx[t].sh)
#define SH(t) ((x_tx[t].h + (1 << x_tx[t].sh) - 1) >> x_tx[t].sh)
static struct { WORD w, h, pw, ph; BYTE kind, vf, sh, fresh; } x_tx[GX_TEX];      /* fresh: made without contents, nothing in it yet: the card's memory shows old scraps there */                 /* kind: 1 as given, 2 one channel and 4 alpha (both as intensity: every channel has the value), 3 two channels */
static struct { BYTE *p; DWORD n; BYTE used, map; } x_bf[GX_BUF];
static GSH x_sh[GX_SH]; static GPR *x_pr[GX_PR]; static struct { BYTE used; unsigned tex, rb; } x_fb[GX_FB];
static struct { BYTE en, norm; int size; GLenum type; int stride; const BYTE *p; unsigned buf, div; float cur[4]; } x_at[16]; static unsigned x_inst;
static unsigned x_abuf, x_ebuf, x_prog, x_act, x_bound[16], x_real[4], x_cur_fb; static int x_on[4] = { -1, -1, -1, -1 };
static HWND x_lw; static HDC x_ldc;                         /* a menu or bubble that is drawn in the hidden window (soft windows, below) */
static int x_stat = -1;
/* GFXEX_STAT=1: the time stamp counter by kind of work, each moment counted once (a kind inside another one stops the other one's clock). What other threads take in between is in it. */
enum { C_OUT, C_EVAL, C_MASK, C_GRAD, C_DRAW, C_EMIT, C_COPY, C_UP, C_SHOW, C_FB, C_N }; static int x_cat; static unsigned __int64 x_ct[C_N], x_ctl;
static __inline__ unsigned __int64 tsc(void) { unsigned l, h; __asm__ volatile("rdtsc" : "=a"(l), "=d"(h)); return (unsigned __int64)h << 32 | l; }
static int cat(int c) { unsigned __int64 t; int o = x_cat; if (x_stat <= 0) return 0; t = tsc(); x_ct[o] += t - x_ctl; x_ctl = t; x_cat = c; return o; }
static void uncat(int *o) { cat(*o); }
#define KIND(c) int kind_ __attribute__((cleanup(uncat), unused)) = cat(c)
static DWORD x_ts[GX_TEX], x_tsn;                              /* a new number each time a texture gets new contents or parameters */
static int x_vp[4], x_fbdrawn, x_windrawn, x_upack[4] = { 4, 0, 0, 0 };           /* alignment, row length, skip rows, skip pixels */
static int g_gl32 = -1; static DWORD x_serial, x_nwarn;
#define XW(...) do { if (x_nwarn++ < 200) lprintf(__VA_ARGS__); } while (0)

typedef void (WINAPI *X_AT)(GLenum); typedef void (WINAPI *X_BT)(GLenum, unsigned); typedef void (WINAPI *X_TI)(GLenum, int, int, int, int, int, GLenum, GLenum, const void *);
typedef void (WINAPI *X_TS)(GLenum, int, int, int, int, int, GLenum, GLenum, const void *); typedef void (WINAPI *X_PS)(GLenum, int); typedef void (WINAPI *X_PTR)(int, GLenum, int, const void *);
typedef void (WINAPI *X_TI2)(int, int, int, int, GLenum, GLenum, void *);
#define SOFT_W 512
#define SOFT_H 800
typedef void (WINAPI *X_CT)(GLenum, int, int, int, int, int, int, int); typedef void (WINAPI *X_DE)(GLenum, int, GLenum, const void *);
static X_AT r_act, r_cact; static unsigned (WINAPI *r_genfs)(unsigned); static void (WINAPI *r_bindfs)(unsigned); static void (WINAPI *r_beginfs)(void); static void (WINAPI *r_endfs)(void); static void (WINAPI *r_smap)(unsigned, unsigned, GLenum);
static void (WINAPI *r_c2)(GLenum, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned); static void (WINAPI *r_c3)(GLenum, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned);
static void (WINAPI *r_a1)(GLenum, unsigned, unsigned, unsigned, unsigned, unsigned); static void (WINAPI *r_k)(unsigned, const float *); static void (WINAPI *r_bfs)(GLenum, GLenum, GLenum, GLenum); static unsigned x_fsv[2]; static int x_procs, x_fson, x_usefs;
/* a call that takes the driver long: it draws or copies in software then */
static DWORD x_ms; static int x_nofx;                       /* time of this picture in such calls; 1: no framebuffers any more, they block Windows */
static int x_slowd;      /* slow draws in this picture of the window */
static void slow(const char *w, DWORD t0, int a, int b) { static LONG n; DWORD d = GetTickCount() - t0; if (x_cur_fb) x_ms += d; else if (d >= 60 && w[0] == 'd') x_slowd++; if (d >= 60 && InterlockedIncrement(&n) <= 60) lprintf("gl32: SLOW %s %lu ms (%d, %d) program %u framebuffer %u\r\n", w, d, a, b, x_prog, x_cur_fb); }
static void *rp(const char *n) { typedef PROC (WINAPI *T)(LPCSTR); return (void *)REAL(T, OGL_wglGetProcAddress)(n); }

/* ANGLE is a DLL of its own in some programs, and built into the browser's main DLL in Chromium and Edge */
static int angle_host(void) { return GetModuleHandleA("libGLESv2.dll") || GetModuleHandleA("chrome.dll") || GetModuleHandleA("msedge.dll") || GetModuleHandleA("libcef.dll"); }
/* 1 = this program is ANGLE on a driver without GLSL (GFXEX_GL32=1 / 0: always / never; 2: ANGLE on any driver, for tests) */
static int gl32_mode(void)
{
    const char *e; char v[8] = ""; int force = -1;
    if (g_gl32 >= 0) return g_gl32;
    if (GetEnvironmentVariableA("GFXEX_GL32", v, sizeof v)) force = v[0] - '0';
    if (force == 0 || (force != 1 && !angle_host())) return g_gl32 = 0;
    e = real_ext(); if (!e) return 0;                      /* no context yet: ask again */
    g_gl32 = force > 0 || !has_ext(e, "GL_ARB_fragment_shader");
    if (g_gl32) lputs("OpenGL 3.2 from this layer (as much as ANGLE uses for OpenGL ES 2.0)\r\n");
    return g_gl32;
}
static void procs(void)
{
    if (x_procs) return;
    x_procs = 1; r_act = rp("glActiveTextureARB"); r_cact = rp("glClientActiveTextureARB"); r_bfs = rp("glBlendFuncSeparateEXT"); if (!r_bfs) r_bfs = rp("glBlendFuncSeparate");
    r_genfs = rp("glGenFragmentShadersATI"); r_bindfs = rp("glBindFragmentShaderATI"); r_beginfs = rp("glBeginFragmentShaderATI"); r_endfs = rp("glEndFragmentShaderATI"); r_smap = rp("glSampleMapATI");
    r_c2 = rp("glColorFragmentOp2ATI"); r_c3 = rp("glColorFragmentOp3ATI"); r_a1 = rp("glAlphaFragmentOp1ATI"); r_k = rp("glSetFragmentShaderConstantATI");
    x_usefs = has_ext(real_ext(), "GL_ATI_fragment_shader") && r_genfs && r_bindfs && r_beginfs && r_endfs && r_smap && r_c2 && r_c3 && r_a1 && r_k;
    lprintf("gl32: multitexture %s, fragment shaders %s, separate blending %s\r\n", r_act && r_cact ? "yes" : "NO", x_usefs ? "yes" : "NO", r_bfs ? "yes" : "no");
}
static int x_unow = -1, x_env;
static void unit(int u) { if (x_unow != u && r_act) { r_act(0x84C0 + u); x_unow = u; } }
static void rbind(int u, unsigned t) { tr5(0x10009, u, t, 0, 0); if (x_real[u] != t || !t) { unit(u); REAL(X_BT, OGL_glBindTexture)(0x0DE1, t); x_real[u] = t; } }
static void ton(int u, int on) { if (x_on[u] != on) { unit(u); if (on) REAL(T_E, OGL_glEnable)(0x0DE1); else REAL(T_E, OGL_glDisable)(0x0DE1); x_on[u] = on; } }
static WORD wpot(int n) { int p = 1; while (p < n) p <<= 1; return (WORD)p; }

/* ------------------------------------------------------------------ textures */
static GLenum tfmt(int kind, GLenum f) { return kind == 2 || kind == 4 ? 0x1909 : kind == 3 ? 0x190A : f; }
static void sub(unsigned t, int x, int y, int w, int h, GLenum f, GLenum ty, const void *p)
{ KIND(C_UP);
    x_tx[t].vf = 0;
    int k = x_tx[t].kind, W = x_tx[t].w, H = x_tx[t].h; GLenum g = tfmt(k, f); X_TS ts = REAL(X_TS, OGL_glTexSubImage2D); X_PS ps = REAL(X_PS, OGL_glPixelStorei);
    ts(0x0DE1, 0, x, y, w, h, g, ty, p);
    if ((x + w == W && W < x_tx[t].pw) || (y + h == H && H < x_tx[t].ph)) {          /* the last column and row once more outside: linear filtering reads them */
        int rl = x_upack[1] ? x_upack[1] : w, cx = x + w == W && W < x_tx[t].pw, cy = y + h == H && H < x_tx[t].ph;
        ps(0x0CF2, rl);
        if (cx) { ps(0x0CF4, x_upack[3] + w - 1); ts(0x0DE1, 0, W, y, 1, h, g, ty, p); ps(0x0CF4, x_upack[3]); }
        if (cy) { ps(0x0CF3, x_upack[2] + h - 1); ts(0x0DE1, 0, x, H, w, 1, g, ty, p); if (cx) { ps(0x0CF4, x_upack[3] + w - 1); ts(0x0DE1, 0, W, H, 1, 1, g, ty, p); ps(0x0CF4, x_upack[3]); } ps(0x0CF3, x_upack[2]); }
        ps(0x0CF2, x_upack[1]);
    }
}
/* a texture gets contents: new ones? A small picture is often handed over again unchanged (Chromium: a toolbar button for every picture). */
static DWORD hmix(DWORD h, const void *p, int n);
static void tnew(unsigned t, int x, int y, int w, int h, GLenum f, GLenum ty, const BYTE *p)
{
    static struct { DWORD h, ser; } L[GX_TEX]; DWORD k = 0x811C9DC5; int i, bp = ty != 0x1401 ? 0 : f == 0x1908 || f == 0x80E1 ? 4 : f == 0x1903 || f == 0x1906 || f == 0x1909 ? 1 : 0, row; if (t >= GX_TEX) return;
    if (p && bp && w > 0 && h > 0 && w * h <= 16384) {
        row = (x_upack[1] ? x_upack[1] : w) * bp; row = (row + x_upack[0] - 1) / x_upack[0] * x_upack[0]; p += x_upack[2] * row + x_upack[3] * bp;
        k = hmix(k, &x, 4); k = hmix(k, &y, 4); k = hmix(k, &w, 4); k = hmix(k, &h, 4); k = hmix(k, &f, 4); for (i = 0; i < h; i++) k = hmix(k, p + i * row, w * bp);
        if (L[t].h == k && L[t].ser == x_ts[t] && x_ts[t]) return;
        x_ts[t] = ++x_tsn; L[t].h = k; L[t].ser = x_ts[t]; return;
    }
    x_ts[t] = ++x_tsn;
}
/* Out of the back buffer into a texture of the program. ATI's Windows 98 driver keeps a texture that was filled by a copy only on the card, and when it moves it from there or
 * another context uses it, a texture with rows of 1024 bytes and more loses parts, in bricks of 64 texels: a third at 256 texels, all at 1024 (tools/glback.c, glback2.c;
 * YouTube's glow in Chromium: white and orange blocks). Small ones, which stay for long (a canvas), are read and given again: whole, at most 3 ms. Large ones are
 * mostly new in every picture and too slow for that (14 ms at 512x512); they are copied, unless nobody but another context can use them (ANGLE's hidden window). */
static int offscreen(void);
/* glCopyTexSubImage2D of ATI's Windows 98 driver takes a way through main memory: the chip first draws the picture into a buffer there, a new one each time (pitch = the picture's
 * width). While a page loads, the chip now and then stops for ever in just that step (12 of 12 hangs recorded 2026-12-31). GFXEX_FBCOPY: 0 = copied, nothing else;
 * 1 = read and given again instead; 2 = copied, and the chip has to be ready before and after it. */
typedef void (WINAPI *X_V0)(void);
static int fbway(void) { static int m = -1; if (m < 0) { char b[4]; m = GetEnvironmentVariableA("GFXEX_FBCOPY", b, 4) == 1 ? b[0] - '0' : win9x() ? 2 : 0; } return m; }
static void cardcopy(int x, int y, int sx, int sy, int w, int h)
{
    X_V0 fin = REAL(X_V0, OGL_glFinish); int f = fbway() == 2; tr5(0x1000B, f, w << 16 | h, x << 16 | (y & 0xFFFF), sx << 16 | (sy & 0xFFFF));
    if (f) fin(); REAL(X_CT, OGL_glCopyTexSubImage2D)(0x0DE1, 0, x, y, sx, sy, w, h); if (f) fin(); tr5(0x1000C, 0, 0, 0, 0);
}
static DWORD x_cpn[4];                                       /* large copies: made, microseconds, left out because nothing had changed, since the last line */
static void cpstat(void) { static DWORD last; DWORD t = GetTickCount(); if (t - last < 5000) return; lprintf("gl32: large framebuffer pictures in %lu ms: %lu handed over in %lu us, %lu unchanged\r\n", t - last, x_cpn[0], x_cpn[1], x_cpn[2]); last = t; x_cpn[0] = x_cpn[1] = x_cpn[2] = 0; }
static void readcopy(int x, int y, int sx, int sy, int w, int h);
static void keepcopy(unsigned t, int x, int y, int sx, int sy, int w, int h)
{ KIND(C_COPY); tr5(0x10001, t, w << 16 | h, x_tx[t].pw << 16 | x_tx[t].ph, sx << 16 | (sy & 0xFFFF));
    if (x_tx[t].pw <= 128 || w <= 0 || h <= 0 || !(offscreen() || fbway() == 1 || w * h <= 65536)) { cardcopy(x, y, sx, sy, w, h); return; }
    readcopy(x, y, sx, sy, w, h);
}
static void readcopy(int x, int y, int sx, int sy, int w, int h)
{
    static BYTE *m; static int mn; int k; X_PS ps = REAL(X_PS, OGL_glPixelStorei);
    if (w * h * 4 > mn) { if (m) VirtualFree(m, 0, MEM_RELEASE); mn = w * h * 4; m = VirtualAlloc(NULL, mn, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); if (!m) { mn = 0; cardcopy(x, y, sx, sy, w, h); return; } }
    for (k = w * h < 16384 ? 2 : 1; k > 0; k--) { REAL(X_TI2, OGL_glReadPixels)(sx, sy, w, h, 0x80E1, 0x1401, m); if (k > 1) REAL(void (WINAPI *)(void), OGL_glFinish)(); }      /* a small one may be the result of the read before */
    ps(0x0CF5, 4); ps(0x0CF2, 0); ps(0x0CF3, 0); ps(0x0CF4, 0); REAL(X_TS, OGL_glTexSubImage2D)(0x0DE1, 0, x, y, w, h, 0x80E1, 0x1401, m); ps(0x0CF5, x_upack[0]); ps(0x0CF2, x_upack[1]); ps(0x0CF3, x_upack[2]); ps(0x0CF4, x_upack[3]);
}
/* ATI's Windows 98 driver takes and gives back card and AGP memory while the chip may still be reading from it; the chip then hung now and then, waiting for a texture for ever
 * (2026-12-31, suspected, not proven). So it has to finish first. GFXEX_CALM=0: not. */
static void calm(int bytes) { tr5(0x10008, bytes, 0, 0, 0); static int on = -1; if (on < 0) { char b[4]; on = win9x() && !(GetEnvironmentVariableA("GFXEX_CALM", b, 4) == 1 && b[0] == '0'); } if (on && bytes >= 65536) REAL(void (WINAPI *)(void), OGL_glFinish)(); }
static void WINAPI y_glTexImage2D(GLenum tg, int lv, int in, int w, int h, int b, GLenum f, GLenum ty, const void *p)
{
    if (!lv) tnew(x_bound[x_act], 0, 0, w, h, f, ty, p);
    unsigned t = x_bound[x_act]; int k = 1, i2 = in; X_TI ti = REAL(X_TI, OGL_glTexImage2D);
    if (tg != 0x0DE1 || !t || t >= GX_TEX) { if (tg == 0x0DE1) XW("gl32: glTexImage2D on texture %u\r\n", t); return; }
    if (lv) return;
    if (f == 0x1903) { k = 2; i2 = 0x804B; } else if (f == 0x8227) { k = 3; i2 = 0x8045; } else if (f == 0x1906) { k = 4; i2 = 0x804B; } else if (f == 0x1909) i2 = 0x8040; else if (f == 0x190A) i2 = 0x8045;
    else if (f == 0x1907) i2 = 0x8051; else i2 = 0x8058;
    if (ty != 0x1401 && ty != 0x8367 && ty != 0x8035 && ty != 0x8363 && ty != 0x8033 && ty != 0x8034) { XW("gl32: texture type %04x (format %04x, internal %04x)\r\n", ty, f, in); if (p) return; ty = 0x1401; }
    if (f == 0x84F9 || f == 0x1902) { x_tx[t].w = w; x_tx[t].h = h; return; }       /* depth textures: only announced */
    x_tx[t].w = w; x_tx[t].h = h; x_tx[t].pw = wpot(w); x_tx[t].ph = wpot(h); x_tx[t].kind = k; x_tx[t].vf = 0; x_tx[t].sh = 0; x_tx[t].fresh = !p;
    tr5(0x10002, t, x_tx[t].pw << 16 | x_tx[t].ph, i2, p != NULL);
    calm(x_tx[t].pw * x_tx[t].ph * 4); unit(0); rbind(0, t); ti(0x0DE1, 0, i2, x_tx[t].pw, x_tx[t].ph, 0, tfmt(k, f), ty, x_tx[t].pw == w && x_tx[t].ph == h ? p : NULL);
    if (p && !(x_tx[t].pw == w && x_tx[t].ph == h)) sub(t, 0, 0, w, h, f, ty, p);
    (void)b;
}
static int copyout(unsigned t, int x, int y, int sx, int sy, int w, int h); static unsigned x_rd_fb; static int flipped(void); static void fb_begin(int clear);
/* the texture's store in 1 / 2^k of its size; what was in it is lost: 1 */
static int small(unsigned t, int k)
{
    if (t >= GX_TEX || !x_tx[t].w || x_tx[t].sh == k) return 0;
    x_tx[t].sh = (BYTE)k; x_tx[t].pw = wpot(SW(t)); x_tx[t].ph = wpot(SH(t)); x_tx[t].vf = 0; x_ts[t] = ++x_tsn;
    calm(x_tx[t].pw * x_tx[t].ph * 4); unit(0); rbind(0, t); REAL(X_TI, OGL_glTexImage2D)(0x0DE1, 0, 0x8058, x_tx[t].pw, x_tx[t].ph, 0, 0x1908, 0x1401, NULL); return 1;
}
static void WINAPI y_glTexSubImage2D(GLenum tg, int lv, int x, int y, int w, int h, GLenum f, GLenum ty, const void *p) { tr5(0x10004, x_bound[x_act], x << 16 | (y & 0xFFFF), w << 16 | h, f << 16 | ty); unsigned t = x_bound[x_act]; if (tg != 0x0DE1 || !t || t >= GX_TEX || lv || !w || !h) return; small(t, 0); x_tx[t].fresh = 0; tnew(t, x, y, w, h, f, ty, p); unit(0); rbind(0, t); sub(t, x, y, w, h, f, ty, p); }
/* the program reads from the framebuffer it has on: its picture must be in the back buffer, not only in its texture (scraps of the page came out of it:
 * the glow round a YouTube film, the first time in full screen) */
static void readable(void) { if (x_cur_fb && x_rd_fb == x_cur_fb && !x_fbdrawn && !flipped()) { static LONG n; if (InterlockedIncrement(&n) <= 10) lprintf("gl32: framebuffer %u is read before anything is drawn in it again\r\n", x_cur_fb); fb_begin(0); } }
static void WINAPI y_glCopyTexSubImage2D(GLenum tg, int lv, int x, int y, int sx, int sy, int w, int h) { unsigned t = x_bound[x_act]; if (t < GX_TEX) x_ts[t] = ++x_tsn; if (tg != 0x0DE1 || !t || t >= GX_TEX || lv) return; small(t, 0); x_tx[t].fresh = 0; readable(); unit(0); rbind(0, t); if (copyout(t, x, y, sx, sy, w, h)) return; x_tx[t].vf = 0; keepcopy(t, x, y, sx, sy, w, h); }
static void WINAPI y_glReadPixels(int x, int y, int w, int h, GLenum f, GLenum ty, void *p) { readable(); REAL(X_TI2, OGL_glReadPixels)(x, y, w, h, f, ty, p); }
static void WINAPI y_glCopyTexImage2D(GLenum tg, int lv, GLenum in, int x, int y, int w, int h, int b) { (void)b; y_glTexImage2D(tg, lv, in, w, h, 0, 0x1908, 0x1401, NULL); y_glCopyTexSubImage2D(tg, lv, 0, 0, x, y, w, h); }
static void WINAPI y_glBindTexture(GLenum tg, unsigned t) { PARK(); if (tg != 0x0DE1) return; x_bound[x_act] = t; unit(0); rbind(0, t); }
static void WINAPI y_glActiveTexture(GLenum u) { x_act = (u - 0x84C0) & 15; }
static void WINAPI y_glGenTextures(int n, unsigned *o) { typedef void (WINAPI *T)(int, unsigned *); REAL(T, OGL_glGenTextures)(n, o); }
static void fb_end(void); static int fb_target(unsigned t) { return x_cur_fb && x_fbdrawn == 1 && x_fb[x_cur_fb].tex == t; }
static void WINAPI y_glDeleteTextures(int n, const unsigned *o)
{ { int q; for (q = 0; q < n; q++) tr5(0x10005, o[q], 0, 0, 0); } calm(1 << 20);
    typedef void (WINAPI *T)(int, const unsigned *); int i, k; if (!o) return;
    for (i = 0; i < n; i++) if (o[i] && fb_target(o[i])) fb_end();
    for (i = 0; i < n; i++) { if (o[i] < GX_TEX) x_tx[o[i]].w = 0; for (k = 0; k < 4; k++) if (x_real[k] == o[i]) x_real[k] = 0; for (k = 0; k < 16; k++) if (x_bound[k] == o[i]) x_bound[k] = 0; }
    REAL(T, OGL_glDeleteTextures)(n, o);
}
static void WINAPI y_glTexParameteri(GLenum tg, GLenum pn, int v)
{
    static WORD tp[GX_TEX][4];
    unsigned t = x_bound[x_act]; if (tg != 0x0DE1 || !t) return;
    if (pn == 0x2801 || pn == 0x2800) { v = v == 0x2600 || v == 0x2700 || v == 0x2702 ? 0x2600 : 0x2601; }           /* no mipmaps here */
    else if (pn == 0x2802 || pn == 0x2803) v = v == 0x2901 && t < GX_TEX && x_tx[t].pw == x_tx[t].w ? 0x2901 : 0x812F;
    else return;                                                                    /* levels, LOD, comparison, swizzle */
    if (t < GX_TEX && tp[t][pn & 3] != (WORD)v) { tp[t][pn & 3] = (WORD)v; x_ts[t] = ++x_tsn; }     /* the same value again (Skia: for every picture) is no change */
    unit(0); rbind(0, t); REAL(T_TPI, OGL_glTexParameteri)(tg, pn, v);
}
static void WINAPI y_glTexParameterf(GLenum tg, GLenum pn, float v) { y_glTexParameteri(tg, pn, (int)v); }
static void WINAPI y_glTexParameteriv(GLenum tg, GLenum pn, const int *v) { y_glTexParameteri(tg, pn, *v); }
static void WINAPI y_glTexParameterfv(GLenum tg, GLenum pn, const float *v) { y_glTexParameteri(tg, pn, (int)*v); }
static void WINAPI y_glPixelStorei(GLenum p, int v)
{
    if (p == 0x0CF5) x_upack[0] = v; else if (p == 0x0CF2) x_upack[1] = v; else if (p == 0x0CF3) x_upack[2] = v; else if (p == 0x0CF4) x_upack[3] = v;
    else if (p != 0x0D05 && p != 0x0D02 && p != 0x0D03 && p != 0x0D04) return;
    REAL(X_PS, OGL_glPixelStorei)(p, v);
}

/* ------------------------------------------------------------------ buffers (system memory) */
static unsigned *bslot(GLenum t) { return t == 0x8892 ? &x_abuf : t == 0x8893 ? &x_ebuf : NULL; }
static int balloc(unsigned b, DWORD n) { if (b >= GX_BUF) return 0; if (n > x_bf[b].n || !x_bf[b].p) { if (x_bf[b].p) HeapFree(GetProcessHeap(), 0, x_bf[b].p); x_bf[b].p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n + 16); } x_bf[b].n = x_bf[b].p ? n : 0; return x_bf[b].p != NULL; }
static void WINAPI y_glGenBuffers(int n, unsigned *o) { int i, k; for (i = 0; i < n; i++) { for (k = 1; k < GX_BUF && x_bf[k].used; k++) ; if (k == GX_BUF) { XW("gl32: too many buffers\r\n"); k = 0; } else x_bf[k].used = 1; o[i] = k; } }
static void WINAPI y_glDeleteBuffers(int n, const unsigned *o) { int i; for (i = 0; i < n; i++) if (o[i] && o[i] < GX_BUF) { if (x_bf[o[i]].p) HeapFree(GetProcessHeap(), 0, x_bf[o[i]].p); ZeroMemory(&x_bf[o[i]], sizeof x_bf[0]); if (x_abuf == o[i]) x_abuf = 0; if (x_ebuf == o[i]) x_ebuf = 0; } }
static void WINAPI y_glBindBuffer(GLenum t, unsigned b) { unsigned *s = bslot(t); if (s) *s = b; else if (b) XW("gl32: glBindBuffer(%04x)\r\n", t); }
static void WINAPI y_glBufferData(GLenum t, int n, const void *p, GLenum u) { unsigned *s = bslot(t); (void)u; if (s && *s && balloc(*s, n) && p) CopyMemory(x_bf[*s].p, p, n); }
static void WINAPI y_glBufferSubData(GLenum t, int o, int n, const void *p) { unsigned *s = bslot(t); if (s && *s && *s < GX_BUF && x_bf[*s].p && o >= 0 && (DWORD)(o + n) <= x_bf[*s].n) CopyMemory(x_bf[*s].p + o, p, n); }
static void *WINAPI y_glMapBufferRange(GLenum t, int o, int n, unsigned a) { unsigned *s = bslot(t); (void)a; return s && *s && *s < GX_BUF && x_bf[*s].p && (DWORD)(o + n) <= x_bf[*s].n ? x_bf[*s].p + o : NULL; }
static void *WINAPI y_glMapBuffer(GLenum t, unsigned a) { unsigned *s = bslot(t); (void)a; return s && *s && *s < GX_BUF ? x_bf[*s].p : NULL; }
static BYTE WINAPI y_glUnmapBuffer(GLenum t) { (void)t; return 1; }
static void WINAPI y_glGenVertexArrays(int n, unsigned *o) { static unsigned k = 1; while (n--) *o++ = k++; }
static void WINAPI y_glBindVertexArray(unsigned v) { static unsigned was; if (v != was && was) XW("gl32: vertex array %u after %u (one state only)\r\n", v, was); was = v; }

/* ------------------------------------------------------------------ shaders and programs */
static unsigned WINAPI y_glCreateShader(GLenum t) { int i; for (i = 1; i < GX_SH; i++) if (!x_sh[i].used) { ZeroMemory(&x_sh[i], sizeof x_sh[0]); x_sh[i].used = 1; x_sh[i].frag = t == 0x8B30; return i; } return 0; }
static void WINAPI y_glShaderSource(unsigned s, int n, const char *const *p, const int *l)
{
    int i, t = 0, k; char *b; if (s >= GX_SH || !x_sh[s].used) return;
    for (i = 0; i < n; i++) t += l && l[i] >= 0 ? l[i] : lstrlenA(p[i]);
    if (!(b = HeapAlloc(GetProcessHeap(), 0, t + 1))) return;
    for (i = t = 0; i < n; i++) { k = l && l[i] >= 0 ? l[i] : lstrlenA(p[i]); CopyMemory(b + t, p[i], k); t += k; }
    b[t] = 0; if (x_sh[s].src) HeapFree(GetProcessHeap(), 0, x_sh[s].src); x_sh[s].src = b;
}
static void logsrc(const char *s) { char b[920]; int n = lstrlenA(s); while (n > 0) { int k = n > 900 ? 900 : n; lstrcpynA(b, s, k + 1); lputs(b); s += k; n -= k; } lputs("\r\n"); }
static void WINAPI y_glCompileShader(unsigned s)
{
    if (s >= GX_SH || !x_sh[s].src) return;
    if (x_sh[s].c) HeapFree(GetProcessHeap(), 0, x_sh[s].c);
    x_sh[s].c = compile(x_sh[s].src, x_sh[s].frag); x_sh[s].ok = x_sh[s].c && !x_sh[s].c->bad;
    if (!x_sh[s].ok) { lprintf("gl32: %s shader NOT understood (reason %d):\r\n", x_sh[s].frag ? "fragment" : "vertex", x_sh[s].c ? x_sh[s].c->bad : -1); logsrc(x_sh[s].src); }
}
static void WINAPI y_glGetShaderiv(unsigned s, GLenum p, int *v) { *v = p == 0x8B81 ? (s < GX_SH && x_sh[s].ok) : p == 0x8B4F ? (s < GX_SH && x_sh[s].frag ? 0x8B30 : 0x8B31) : 0; }
static void WINAPI y_glGetInfoLog(unsigned s, int n, int *l, char *b) { (void)s; if (n > 0 && b) b[0] = 0; if (l) *l = 0; }
static void WINAPI y_glDeleteShader(unsigned s) { if (s && s < GX_SH && x_sh[s].used) { if (x_sh[s].src) HeapFree(GetProcessHeap(), 0, x_sh[s].src); if (x_sh[s].c) HeapFree(GetProcessHeap(), 0, x_sh[s].c); ZeroMemory(&x_sh[s], sizeof x_sh[0]); } }
static GPR *gpr(unsigned p) { return p && p < GX_PR ? x_pr[p] : NULL; }
static unsigned WINAPI y_glCreateProgram(void) { int i; for (i = 1; i < GX_PR; i++) if (!x_pr[i]) { x_pr[i] = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(GPR)); return x_pr[i] ? i : 0; } return 0; }
static void prfree(GPR *p) { if (p->v) jit_free(p->v); if (p->f) jit_free(p->f); if (p->v) HeapFree(GetProcessHeap(), 0, p->v); if (p->f) HeapFree(GetProcessHeap(), 0, p->f); p->v = p->f = NULL; }
static void WINAPI y_glDeleteProgram(unsigned n) { GPR *p = gpr(n); if (p) { prfree(p); HeapFree(GetProcessHeap(), 0, p); x_pr[n] = NULL; if (x_prog == n) x_prog = 0; } }
static void WINAPI y_glAttachShader(unsigned n, unsigned s) { GPR *p = gpr(n); if (p && s < GX_SH) { if (x_sh[s].frag) p->fs = s; else p->vs = s; } }
static void WINAPI y_glDetachShader(unsigned n, unsigned s) { (void)n; (void)s; }
static void WINAPI y_glBindAttribLocation(unsigned n, unsigned i, const char *a) { GPR *p = gpr(n); int k; if (!p) return; for (k = 0; k < p->nbind; k++) if (!lstrcmpA(p->bind[k].n, a)) break; if (k < 16) { lstrcpynA(p->bind[k].n, a, 48); p->bind[k].loc = i; if (k == p->nbind) p->nbind++; } }
static int WINAPI y_glGetAttribLocation(unsigned n, const char *a) { GPR *p = gpr(n); int k; if (p) for (k = 0; k < p->nbind; k++) if (!lstrcmpA(p->bind[k].n, a)) return p->bind[k].loc; return -1; }
static CODE *cdup(CODE *c) { CODE *d = HeapAlloc(GetProcessHeap(), 0, sizeof *d); if (d) CopyMemory(d, c, sizeof *d); return d; }
static int uses(CODE *c, int fn) { int i; for (i = 0; i < c->nnd; i++) if (c->nd[i].op == N_CALL && c->nd[i].a == fn) return 1; return 0; }
static void WINAPI y_glLinkProgram(unsigned n)
{
    GPR *p = gpr(n); int i, k, used = 0; if (!p) return;
    p->linked = 0; if (!x_sh[p->vs].ok || !x_sh[p->fs].ok) { lprintf("gl32: program %u: a shader is missing or not understood\r\n", n); return; }
    prfree(p); p->v = cdup(x_sh[p->vs].c); p->f = cdup(x_sh[p->fs].c); if (!p->v || !p->f) return;
    p->nvin = p->nfin = p->nun = p->nsamp = 0; p->outv = -1; p->cov = 0;
    for (i = 0; i < p->v->nv; i++) if (p->v->v[i].kind == 2 && p->nvin < 16) p->vin[p->nvin++] = i;
    for (i = 0; i < p->nvin; i++) { k = y_glGetAttribLocation(n, p->v->v[p->vin[i]].n); if (k >= 0) used |= 1 << k; }
    for (i = 0; i < p->nvin; i++) if (y_glGetAttribLocation(n, p->v->v[p->vin[i]].n) < 0) { for (k = 0; used >> k & 1; k++) ; used |= 1 << k; y_glBindAttribLocation(n, k, p->v->v[p->vin[i]].n); }
    for (i = 0; i < p->f->nv; i++) { VAR *v = &p->f->v[i];
        if (v->kind == 2 && p->nfin < 16) { p->fin[p->nfin] = i; p->fout_v[p->nfin++] = vfind(p->v, v->n); }
        if (v->kind == 3 && (p->outv < 0 || i > 1)) p->outv = i;
        if (v->kind == 4) p->nsamp++; }
    for (i = 0; i < p->f->nnd; i++) if (p->f->nd[i].op == N_VAR && p->f->v[p->f->nd[i].x].kind == 6) p->cov = 1;
    if (uses(p->f, F_LEN) || uses(p->f, F_SQRT) || uses(p->f, F_SMOOTH) || uses(p->f, F_DIST) || uses(p->f, F_ISQRT)) p->cov |= 2;
    if (uses(p->f, F_FWIDTH) || uses(p->f, F_DFDX) || uses(p->f, F_DFDY)) p->cov |= 6;
    p->u_rad = p->u_rect = p->u_flip = p->dith = -1; p->grad = 0;
    for (i = 0; i < p->f->nv; i++) if (p->f->v[i].kind == 1) { const char *q = p->f->v[i].n, *z; if (find(q, "BorderColor_") || find(q, "thresholds")) p->grad = 1;
        if ((z = find(q, "urange_"))) for (k = 0; k < p->f->nv; k++) if (p->f->v[k].kind == 4) { const char *y = find(p->f->v[k].n, "TextureSampler_0_"); if (y && !lstrcmpA(y + 17, z + 7)) p->dith = k; } }
    for (i = 0; i < p->f->nv; i++) if (p->f->v[i].kind == 1) { const char *q = p->f->v[i].n; if (find(q, "radiusPlusHalf")) p->u_rad = i; else if (find(q, "innerRect")) p->u_rect = i; else if (find(q, "skRTFlip")) p->u_flip = i; }
    p->rrect = p->cov == 3 && p->u_rad >= 0 && p->u_rect >= 0 && p->u_flip >= 0 && p->f->v[p->u_rad].cn == 2 && p->f->v[p->u_rect].cn == 4 && !uses(p->f, F_DIST) && !uses(p->f, F_SMOOTH);
    for (i = 0; i < p->nvin; i++) p->vloc[i] = y_glGetAttribLocation(n, p->v->v[p->vin[i]].n) & 15;
    for (p->nsmp = 0, i = 0; i < p->f->nv; i++) if (p->f->v[i].kind == 4 && p->nsmp < 3 && i != p->dith && !(p->nsamp > 1 && find(p->f->v[i].n, "DstTexture"))) p->smp[p->nsmp++] = i;
    jit_make(p->v, "vertex", n); jit_make(p->f, "fragment", n);
    p->linked = 1; p->lid = p->serial = ++x_serial;
    if (x_stat > 0) logsrc(x_sh[p->fs].src ? x_sh[p->fs].src : "?");
    lprintf("gl32: program %u: %d attributes, %d varyings, %d samplers, coverage %d%s; machine code %d + %d bytes\r\n", n, p->nvin, p->nfin, p->nsamp, p->cov, p->rrect ? " (rounded rectangle)" : "", p->v->jn, p->f->jn);
}
static void WINAPI y_glGetProgramiv(unsigned n, GLenum e, int *v) { GPR *p = gpr(n); *v = e == 0x8B82 || e == 0x8B83 ? (p && p->linked) : 0; }
static void WINAPI y_glUseProgram(unsigned n) { x_prog = n; }
/* a location = variable (+1), shader bit, array element: both shaders may have the uniform, so it goes through the program's table of pairs */
static int WINAPI y_glGetUniformLocation(unsigned n, const char *a)
{
    GPR *p = gpr(n); char b[60]; int i, k, el = 0, v, f; if (!p || !p->linked) return -1;
    lstrcpynA(b, a, 60); for (i = 0; b[i]; i++) if (b[i] == '[') { b[i] = 0; for (k = i + 1; b[k] >= '0' && b[k] <= '9'; k++) el = el * 10 + b[k] - '0'; break; }
    v = vfind(p->v, b); f = vfind(p->f, b); if (v >= 0 && p->v->v[v].kind != 1 && p->v->v[v].kind != 4) v = -1; if (f >= 0 && p->f->v[f].kind != 1 && p->f->v[f].kind != 4) f = -1;
    if (v < 0 && f < 0) return -1;
    for (i = 0; i < p->nun; i++) if (p->un[2 * i] == v && p->un[2 * i + 1] == f) return i | el << 8;
    if (p->nun >= VRMAX) return -1;
    p->un[2 * i] = v; p->un[2 * i + 1] = f; p->nun++; return i | el << 8;
}
static void uset(int loc, int per, int cnt, const float *f, const int *iv)
{
    GPR *p = gpr(x_prog); int s, k, i = loc & 255, el = loc >> 8, ch = 0; if (loc < 0 || !p || i >= p->nun) return;
    for (s = 0; s < 2; s++) { CODE *c = s ? p->f : p->v; int x = p->un[2 * i + s]; VAR *v; if (x < 0) continue; v = &c->v[x]; for (k = 0; k < per * cnt && el * v->cn + k < v->cn * v->cnt; k++) { float q = f ? f[k] : (float)iv[k], *d = &c->st[v->at + el * v->cn + k]; if (*d != q) { *d = q; ch = 1; } } }
    if (ch) p->serial = ++x_serial;
}
#define UF(N) static void WINAPI y_glUniform##N##fv(int l, int c, const float *v) { uset(l, N, c, v, NULL); } static void WINAPI y_glUniform##N##iv(int l, int c, const int *v) { uset(l, N, c, NULL, v); }
UF(1) UF(2) UF(3) UF(4)
static void WINAPI y_glUniform1f(int l, float a) { uset(l, 1, 1, &a, NULL); } static void WINAPI y_glUniform1i(int l, int a) { uset(l, 1, 1, NULL, &a); }
static void WINAPI y_glUniform2f(int l, float a, float b) { float v[2] = { a, b }; uset(l, 2, 1, v, NULL); } static void WINAPI y_glUniform3f(int l, float a, float b, float c) { float v[3] = { a, b, c }; uset(l, 3, 1, v, NULL); }
static void WINAPI y_glUniform4f(int l, float a, float b, float c, float d) { float v[4] = { a, b, c, d }; uset(l, 4, 1, v, NULL); }
static void WINAPI y_glUniformMatrix2fv(int l, int c, BYTE t, const float *v) { (void)t; uset(l, 4, c, v, NULL); } static void WINAPI y_glUniformMatrix3fv(int l, int c, BYTE t, const float *v) { (void)t; uset(l, 9, c, v, NULL); } static void WINAPI y_glUniformMatrix4fv(int l, int c, BYTE t, const float *v) { (void)t; uset(l, 16, c, v, NULL); }

/* ------------------------------------------------------------------ vertex attributes */
static void WINAPI y_glVertexAttribPointer(unsigned i, int n, GLenum t, BYTE nm, int s, const void *p) { if (i < 16) { x_at[i].size = n; x_at[i].type = t; x_at[i].norm = nm; x_at[i].stride = s; x_at[i].p = p; x_at[i].buf = x_abuf; } }
static void WINAPI y_glEnableVertexAttribArray(unsigned i) { if (i < 16) x_at[i].en = 1; } static void WINAPI y_glDisableVertexAttribArray(unsigned i) { if (i < 16) x_at[i].en = 0; }
static void WINAPI y_glVertexAttrib4f(unsigned i, float a, float b, float c, float d) { if (i < 16) { x_at[i].cur[0] = a; x_at[i].cur[1] = b; x_at[i].cur[2] = c; x_at[i].cur[3] = d; } }
static void WINAPI y_glVertexAttrib4fv(unsigned i, const float *v) { y_glVertexAttrib4f(i, v[0], v[1], v[2], v[3]); }
static void fetch(int i, int ix, float *o)
{
    static const BYTE SZ[] = { 1, 1, 2, 2, 4, 4, 4 }; int k, e, sz; const BYTE *p; o[0] = o[1] = o[2] = 0; o[3] = 1;
    if (!x_at[i].en) { for (k = 0; k < 4; k++) o[k] = x_at[i].cur[k]; return; }
    if (x_at[i].div) ix = x_inst / x_at[i].div;
    e = x_at[i].type - 0x1400; if (e < 0 || e > 6) return; sz = SZ[e] * x_at[i].size; p = x_at[i].p + ix * (x_at[i].stride ? x_at[i].stride : sz);
    if (x_at[i].buf) { if (x_at[i].buf >= GX_BUF || !x_bf[x_at[i].buf].p || (DWORD)(ULONG_PTR)p + sz > x_bf[x_at[i].buf].n) return; p += (ULONG_PTR)x_bf[x_at[i].buf].p; }
    for (k = 0; k < x_at[i].size && k < 4; k++) o[k] = e == 6 ? ((const float *)p)[k] : e == 1 ? p[k] / (x_at[i].norm ? 255.0f : 1) : e == 0 ? ((const signed char *)p)[k] / (x_at[i].norm ? 127.0f : 1) : e == 3 ? ((const WORD *)p)[k] / (x_at[i].norm ? 65535.0f : 1) : e == 2 ? ((const short *)p)[k] / (x_at[i].norm ? 32767.0f : 1) : (float)((const int *)p)[k];
}

/* ------------------------------------------------------------------ drawing */
#define GVMAX 1536
typedef struct { float pos[4], col[4], tc[4][2], wx, wy, va[40]; } GVX;
static GVX x_v[GVMAX]; static WORD x_ix[GVMAX * 3]; static int x_init_done;
static struct { DWORD key, used; unsigned tex; WORD pw, ph; short bx, by, bw, bh; float step; WORD tw, th; BYTE tk; } x_mk[32]; static DWORD x_tick;
static struct { unsigned prog; DWORD serial; float A[3][4], b[4]; } x_yuv;
static float fabs_f(float x) { return x < 0 ? -x : x; }
static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
/* What a shader has worked out is kept. A picture of a browser with a film in it has 50 to 65 figures, and all but one or two are the same as in the picture before, so
 * nearly every run of a shader has been made already (2026-12-31: these runs were 28 % of the browser's processor time). The key is a 64-bit checksum of all that goes in: the program and its
 * uniforms (p->uk, worked out again when one changes), the inputs, the test texels (e->sig, 0: not kept) and the pixel. GFXEX_MEMO=0: off, 2: every kept result is worked out again and compared. */
#define MEMO 2048
static struct { DWORD k[2]; float o[4], tc[8][2]; BYTE seen[8], ntex, discard; } x_mf[MEMO]; static struct { DWORD k[2]; float pos[4], va[40]; } x_mv[MEMO]; static int x_memo = -1, x_mhit, x_mmiss, x_mbad;
static void h2(DWORD *h, const void *v, int n) { const DWORD *d = v; DWORD a = h[0], b = h[1]; while (n--) { DWORD x = *d++; a = (a ^ x) * 0x9E3779B1u; a ^= a >> 15; b = (b + x) * 0x85EBCA77u; b ^= b >> 13; } h[0] = a; h[1] = b; }
static int memo_on(void) { if (x_memo < 0) { char b[4]; x_memo = GetEnvironmentVariableA("GFXEX_MEMO", b, 4) == 1 ? b[0] - '0' : 1; } return x_memo; }
static void ukey(GPR *p, DWORD *h)
{
    int s, i; if (p->uks != p->serial) { DWORD q[2] = { 0x811C9DC5u, 0x01234567u }; h2(q, &p->lid, 1); for (s = 0; s < 2; s++) { CODE *c = s ? p->f : p->v; for (i = 0; i < c->nv; i++) if (c->v[i].kind == 1 || c->v[i].kind == 4) h2(q, c->st + c->v[i].at, c->v[i].cn * c->v[i].cnt); } p->uk[0] = q[0]; p->uk[1] = q[1]; p->uks = p->serial; }
    h[0] = p->uk[0]; h[1] = p->uk[1];
}
static void fsrun_(GPR *p, const float *va, float fx, float fy, EVC *e, float *o);
static void fsrun(GPR *p, const float *va, float fx, float fy, EVC *e, float *o)
{
    DWORD h[2]; int i, n = 0, same = 0; float x[4]; if (!e->sig || e->fwm || !memo_on()) { fsrun_(p, va, fx, fy, e, o); return; }
    ukey(p, h); for (i = 0; i < p->nfin; i++) n += p->f->v[p->fin[i]].cn; if (n > 40) n = 40; h2(h, va, n);
    x[0] = fx; x[1] = fy; h2(h, x, 2); h2(h, &e->sig, 1); i = e->noclamp; h2(h, &i, 1); i = (h[0] ^ h[1] >> 7) & (MEMO - 1);
    if (x_mf[i].k[0] == h[0] && x_mf[i].k[1] == h[1]) { x_mhit++; same = 1;
        if (x_memo != 2) { CopyMemory(o, x_mf[i].o, 16); CopyMemory(e->tc, x_mf[i].tc, sizeof e->tc); CopyMemory(e->seen, x_mf[i].seen, 8); e->ntex = x_mf[i].ntex; e->discard = x_mf[i].discard; e->fwk = e->ret = 0; return; } }
    else x_mmiss++;
    ZeroMemory(e->tc, sizeof e->tc); fsrun_(p, va, fx, fy, e, o);
    if (same) { if (memcmp(x_mf[i].o, o, 16) || memcmp(x_mf[i].tc, e->tc, sizeof e->tc) || memcmp(x_mf[i].seen, e->seen, 8) || x_mf[i].ntex != e->ntex || x_mf[i].discard != e->discard) { x_mbad++; XW("gl32: kept result of program %u differs\r\n", x_prog); } return; }
    x_mf[i].k[0] = h[0]; x_mf[i].k[1] = h[1]; CopyMemory(x_mf[i].o, o, 16); CopyMemory(x_mf[i].tc, e->tc, sizeof e->tc); CopyMemory(x_mf[i].seen, e->seen, 8); x_mf[i].ntex = e->ntex; x_mf[i].discard = e->discard;
}
static void fsrun_(GPR *p, const float *va, float fx, float fy, EVC *e, float *o)
{ KIND(x_cat == C_MASK || x_cat == C_GRAD ? x_cat : C_EVAL);
    int i, k, m = 0; CODE *c = p->f; float *q = c->st + c->v[0].at;
    for (i = 0; i < p->nfin; i++) { VAR *v = &c->v[p->fin[i]]; for (k = 0; k < v->cn && m < 40; k++) c->st[v->at + k] = va[m++]; }
    q[0] = fx; q[1] = fy; q[2] = 0; q[3] = 1; e->ntex = e->discard = e->fwk = e->ret = 0; ZeroMemory(e->seen, sizeof e->seen);
    if (p->outv < 0) { o[0] = o[1] = o[2] = o[3] = 0; crun(c, e); return; }
    for (k = 0; k < 4; k++) c->st[c->v[p->outv].at + k] = 0;
    crun(c, e); for (k = 0; k < 4; k++) o[k] = e->discard ? 0 : c->st[c->v[p->outv].at + k];
}
static int x_du = -1;                                       /* the unit of the noise Skia adds to gradients: always its middle, which adds nothing */
static void texels(EVC *e, float r, float g, float b, float a) { int u; { DWORD h[2] = { 77, 99 }; float q[5]; q[0] = r; q[1] = g; q[2] = b; q[3] = a; q[4] = (float)x_du; h2(h, q, 5); e->sig = h[0] | 1; } for (u = 0; u < 8; u++) { e->tv[u][0] = r; e->tv[u][1] = g; e->tv[u][2] = b; e->tv[u][3] = a; } if (x_du >= 0) for (u = 0; u < 4; u++) e->tv[x_du][u] = .5f; }
static void vsrun(GPR *p, int ix, GVX *g)
{ KIND(C_EVAL);
    int i, j, k, m = 0, nva = 0; CODE *c = p->v; EVC e; float a[4]; const float *q;
    DWORD h[2]; int hit = 0, on = memo_on(); if (on) ukey(p, h);
    for (i = 0; i < p->nvin; i++) { VAR *v = &c->v[p->vin[i]]; fetch(p->vloc[i], ix, a); if (on) h2(h, a, 4); for (k = 0; k < v->cn && k < 4; k++) c->st[v->at + k] = a[k]; }
    j = on ? (h[0] ^ h[1] >> 7) & (MEMO - 1) : 0; if (on) { hit = x_mv[j].k[0] == h[0] && x_mv[j].k[1] == h[1]; if (hit) x_mhit++; else x_mmiss++; }
    for (i = 0; i < p->nfin; i++) nva += p->f->v[p->fin[i]].cn; if (nva > 40) nva = 40;
    if (hit && on != 2) { CopyMemory(g->pos, x_mv[j].pos, 16); CopyMemory(g->va, x_mv[j].va, 4 * nva); }
    else {
        ZeroMemory(&e, sizeof e); crun(c, &e); q = c->st + c->v[0].at; for (k = 0; k < 4; k++) g->pos[k] = q[k];
        for (i = 0; i < p->nfin; i++) { int n = p->f->v[p->fin[i]].cn, w = p->fout_v[i]; for (k = 0; k < n && m < 40; k++) g->va[m++] = w >= 0 ? c->st[c->v[w].at + k] : 0; }
        if (hit) { if (memcmp(x_mv[j].pos, g->pos, 16) || memcmp(x_mv[j].va, g->va, 4 * nva)) { x_mbad++; XW("gl32: kept corner of program %u differs\r\n", x_prog); } }
        else if (on) { x_mv[j].k[0] = h[0]; x_mv[j].k[1] = h[1]; CopyMemory(x_mv[j].pos, g->pos, 16); CopyMemory(x_mv[j].va, g->va, 4 * nva); }
    }
    { float w = g->pos[3] != 0 ? g->pos[3] : 1; g->wx = (g->pos[0] / w * 0.5f + 0.5f) * x_vp[2] + x_vp[0]; g->wy = (g->pos[1] / w * 0.5f + 0.5f) * x_vp[3] + x_vp[1]; }
}
static void once(void)
{
    typedef void (WINAPI *T)(void); static const float I[4] = { 1, 1, 1, 1 }; int k; if (x_init_done) return;
    x_init_done = 1; procs(); REAL(T_E, OGL_glMatrixMode)(0x1701); REAL(T, OGL_glLoadIdentity)(); REAL(T_E, OGL_glMatrixMode)(0x1700); REAL(T, OGL_glLoadIdentity)();
    REAL(T_E, OGL_glDisable)(0x0B50); REAL(T_E, OGL_glDisable)(0x0B44); REAL(T_E, OGL_glDisable)(0x0BC0); REAL(T_E, OGL_glDisable)(0x0B60);
    for (k = 3; k >= 0; k--) { unit(k); REAL(T_TPI, OGL_glTexEnvi)(0x2300, 0x2200, 0x2100); REAL(T_E, OGL_glMatrixMode)(0x1702); REAL(T, OGL_glLoadIdentity)(); REAL(T_E, OGL_glMatrixMode)(0x1700); }
    (void)I;
}
/* video: rgb = 4 * ((Y - c0) c1 + (U - 1/2) c2 - (U - 1/2) c3 + (V - 1/2) c4 - (V - 1/2) c5), then x mask; constants of these shaders are 0..1, hence the 4 */
static void yuvshader(int m)
{
    enum { R0 = 0x8921, C0 = 0x8941, MOV = 0x8961, MUL = 0x8964, SUB_ = 0x8965, MAD = 0x8968, X4 = 2, SAT = 0x40, NEG = 4, BIAS = 8, STR = 0x8976 }; int i;
    if (x_fsv[m]) { r_bindfs(x_fsv[m]); return; }
    r_bindfs(x_fsv[m] = r_genfs(1)); r_beginfs(); for (i = 0; i < 3 + m; i++) r_smap(R0 + i, 0x84C0 + i, STR);
    r_c2(SUB_, R0 + 4, 0, 0, R0, 0, 0, C0, 0, 0); r_c2(MUL, R0 + 4, 0, 0, R0 + 4, 0, 0, C0 + 1, 0, 0);
    r_c3(MAD, R0 + 4, 0, 0, R0 + 1, 0, BIAS, C0 + 2, 0, 0, R0 + 4, 0, 0); r_c3(MAD, R0 + 4, 0, 0, R0 + 1, 0, BIAS | NEG, C0 + 3, 0, 0, R0 + 4, 0, 0);
    r_c3(MAD, R0 + 4, 0, 0, R0 + 2, 0, BIAS, C0 + 4, 0, 0, R0 + 4, 0, 0); r_c3(MAD, R0, 0, X4 | SAT, R0 + 2, 0, BIAS | NEG, C0 + 5, 0, 0, R0 + 4, 0, 0);
    if (m) { r_c2(MUL, R0, 0, 0, R0, 0, 0, R0 + 3, 0, 0); r_a1(MOV, R0, 0, R0 + 3, 0, 0); } else r_a1(MOV, R0, 0, 1, 0, 0);
    r_endfs(); lprintf("gl32: video shader %d built, error %04x\r\n", m, REAL(T_ER, OGL_glGetError)());
}
static DWORD hmix(DWORD h, const void *p, int n) { const BYTE *b = p; while (n--) h = (h ^ *b++) * 16777619u; return h; }
/* the mask of vertices f..l (one connected figure): what part of each pixel the fragment shader lets through. Areas whose corners and centre agree are filled. */
/* a place for a new mask: among the older half the one whose texture has the right size already. A loading circle needs a new mask in every picture; making its texture anew each
 * time keeps ATI's driver giving and taking card memory (and the chip hung now and then just while it drew such a figure, 2026-12-31) */
static int mkslot(int old, int w, int h, int kind) { int i, b = -1; for (i = 0; i < 32; i++) if (x_mk[i].tex && x_mk[i].tk == kind && x_mk[i].tw == w && x_mk[i].th == h && x_tick - x_mk[i].used > 12 && (b < 0 || x_mk[i].used < x_mk[b].used)) b = i; return b >= 0 ? b : old; }
static BYTE cover(GPR *p, const float *base, const float *gx, const float *gy, int n, float X, float Y, float ref, EVC *e)
{
    float v[40] = { 0 }, o[4]; int q, k;
    /* how fast a value changes from pixel to pixel (fwidth, dFdx, dFdy) is worked out once for four pixels, two by two, as graphics cards do it: 7 runs instead of 16 */
    int qx = (int)floor_f(X * .5f), qy = (int)floor_f(Y * .5f), known = e->quad && e->qx == qx && e->qy == qy; e->quad = 1; e->qx = qx; e->qy = qy;
    if (p->cov & 4 && !known) for (k = 1; k < 4; k++) { float a = 2 * qx + .5f + (k == 2), b = 2 * qy + .5f + (k == 3); for (q = 0; q < n; q++) v[q] = base[q] + gx[q] * a + gy[q] * b; e->fwm = k; fsrun(p, v, a, b, e, o); }
    for (q = 0; q < n; q++) v[q] = base[q] + gx[q] * X + gy[q] * Y;
    e->fwm = p->cov & 4 ? 4 : 0; fsrun(p, v, X, Y, e, o); e->fwm = 0; return (BYTE)(clamp01(o[3] / ref) * 255 + 0.5f);
}
static int mask(GPR *p, const WORD *tri, int nt, int f, int l, const float *cva, float cx, float cy, const EVC *te)
{ KIND(C_MASK);
    DWORD tk = GetTickCount(); float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, o[4], ref; int i, k, t, n = 0, bx, by, bw, bh, slot = 0; DWORD h = 2166136261u; EVC e = *te; BYTE *m;
    e.quad = 0; e.sig = 0;                                    /* thousands of places: not worth keeping */
    for (i = f; i <= l; i++) { if (x_v[i].wx < x0) x0 = x_v[i].wx; if (x_v[i].wx > x1) x1 = x_v[i].wx; if (x_v[i].wy < y0) y0 = x_v[i].wy; if (x_v[i].wy > y1) y1 = x_v[i].wy; }
    if (x0 < x_vp[0]) x0 = x_vp[0]; if (y0 < x_vp[1]) y0 = x_vp[1]; if (x1 > x_vp[0] + x_vp[2]) x1 = x_vp[0] + x_vp[2]; if (y1 > x_vp[1] + x_vp[3]) y1 = x_vp[1] + x_vp[3];
    bx = (int)floor_f(x0); by = (int)floor_f(y0); bw = (int)-floor_f(-x1) - bx; bh = (int)-floor_f(-y1) - by; if (bw <= 0 || bh <= 0 || bw > 2048 || bh > 2048) return -1;
    for (i = 0; i < p->f->nv; i++) if (p->f->v[i].kind == 1) h = hmix(h, p->f->st + p->f->v[i].at, 4 * p->f->v[i].cn * p->f->v[i].cnt);
    for (i = f; i <= l; i++) h = hmix(h, &x_v[i].wx, 8);
    for (i = 0; i < p->nfin; i++) n += p->f->v[p->fin[i]].cn;
    if (n > 40) n = 40;
    if (!p->nsamp) for (i = f; i <= l; i++) h = hmix(h, x_v[i].va, 4 * n);
    h = hmix(h, &p, 4); h = hmix(h, x_vp, 16);
    for (i = 0; i < 32; i++) { if (x_mk[i].tex && x_mk[i].key == h) { x_mk[i].used = ++x_tick; return i; } if (x_mk[i].used < x_mk[slot].used) slot = i; }
    slot = mkslot(slot, wpot(bw), wpot(bh), 1);
    /* full strength: at the figure's centre, or the greatest of its corners (coverage given by the corners) */
    fsrun(p, cva, cx, cy, &e, o); ref = o[3];
    if (p->cov & 4) for (i = f; i <= l; i++) { fsrun(p, x_v[i].va, x_v[i].wx, x_v[i].wy, &e, o); if (o[3] > ref) ref = o[3]; }
    if (ref < 0.004f) return -1;
    if (!(m = VirtualAlloc(NULL, bw * bh, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) return -1;
    for (t = 0; t + 2 < nt; t += 3) {
        const GVX *A = &x_v[tri[t]], *B = &x_v[tri[t + 1]], *C = &x_v[tri[t + 2]]; float gx[40], gy[40], base[40], det, E[3][3], a0, a1, b0, b1; int X0, Y0, X1, Y1, x, y, in0, in1, jn0, jn1;
        det = (B->wx - A->wx) * (C->wy - A->wy) - (C->wx - A->wx) * (B->wy - A->wy); if (fabs_f(det) < 1e-4f) continue;
        for (k = 0; k < n; k++) { float b = B->va[k] - A->va[k], c = C->va[k] - A->va[k]; gx[k] = (b * (C->wy - A->wy) - c * (B->wy - A->wy)) / det; gy[k] = (c * (B->wx - A->wx) - b * (C->wx - A->wx)) / det; base[k] = A->va[k] - gx[k] * A->wx - gy[k] * A->wy; }
        for (k = 0; k < 3; k++) { const GVX *P = k == 0 ? A : k == 1 ? B : C, *Q = k == 0 ? B : k == 1 ? C : A; float s = det > 0 ? 1 : -1; E[k][0] = -(Q->wy - P->wy) * s; E[k][1] = (Q->wx - P->wx) * s; E[k][2] = -(E[k][0] * P->wx + E[k][1] * P->wy); }
#define INTRI(X, Y) (E[0][0] * (X) + E[0][1] * (Y) + E[0][2] >= -1e-2f && E[1][0] * (X) + E[1][1] * (Y) + E[1][2] >= -1e-2f && E[2][0] * (X) + E[2][1] * (Y) + E[2][2] >= -1e-2f)
#define CV(X, Y) cover(p, base, gx, gy, n, bx + (X) + 0.5f, by + (Y) + 0.5f, ref, &e)
        a0 = A->wx < B->wx ? A->wx : B->wx; if (C->wx < a0) a0 = C->wx; a1 = A->wx > B->wx ? A->wx : B->wx; if (C->wx > a1) a1 = C->wx; b0 = A->wy < B->wy ? A->wy : B->wy; if (C->wy < b0) b0 = C->wy; b1 = A->wy > B->wy ? A->wy : B->wy; if (C->wy > b1) b1 = C->wy;
        X0 = (int)floor_f(a0) - bx; Y0 = (int)floor_f(b0) - by; X1 = (int)-floor_f(-a1) - bx; Y1 = (int)-floor_f(-b1) - by; if (X0 < 0) X0 = 0; if (Y0 < 0) Y0 = 0; if (X1 > bw) X1 = bw; if (Y1 > bh) Y1 = bh;
        /* a rounded rectangle has no hole and no dent: a block whose four corners are let through wholly is so altogether (the middle and the sides are asked as well: an inverted one, whose inside is left out, must not be filled). The inside goes in one piece (a film's window: 10000 runs of the shader fewer) */
        in0 = in1 = jn0 = jn1 = 0; if (p->rrect && X1 - X0 > 32 && Y1 - Y0 > 32) { int q; for (q = 1; q < 128 && 2 * q < X1 - X0 && 2 * q < Y1 - Y0; q += q < 8 ? 1 : 4) if (CV(X0 + q, Y0 + q) == 255 && CV(X1 - 1 - q, Y0 + q) == 255 && CV(X0 + q, Y1 - 1 - q) == 255 && CV(X1 - 1 - q, Y1 - 1 - q) == 255 && CV((X0 + X1) / 2, (Y0 + Y1) / 2) == 255 && CV((X0 + X1) / 2, Y0 + q) == 255 && CV((X0 + X1) / 2, Y1 - 1 - q) == 255 && CV(X0 + q, (Y0 + Y1) / 2) == 255 && CV(X1 - 1 - q, (Y0 + Y1) / 2) == 255) { in0 = X0 + q; in1 = X1 - q; jn0 = Y0 + q; jn1 = Y1 - q; break; } }
        for (y = Y0; y < Y1; y += 16) for (x = X0; x < X1; x += 16) {
            int w = X1 - x < 16 ? X1 - x : 16, g = Y1 - y < 16 ? Y1 - y : 16, i2, j2, all = 1; float l0 = bx + x + 0.5f, l1 = bx + x + w - 0.5f, t0 = by + y + 0.5f, t1 = by + y + g - 0.5f; BYTE a;
            for (k = 0; k < 3; k++) {                       /* the block against each edge: outside, or wholly inside? */
                float hi = E[k][0] * (E[k][0] > 0 ? l1 : l0) + E[k][1] * (E[k][1] > 0 ? t1 : t0) + E[k][2], lo = E[k][0] * (E[k][0] > 0 ? l0 : l1) + E[k][1] * (E[k][1] > 0 ? t0 : t1) + E[k][2]; if (hi < -1e-2f) { all = -1; break; } if (lo < -1e-2f) all = 0; }
            if (all < 0) continue;
            if (x >= in0 && x + w <= in1 && y >= jn0 && y + g <= jn1) { for (j2 = 0; j2 < g; j2++) if (all) FillMemory(m + (y + j2) * bw + x, w, 255); else for (i2 = 0; i2 < w; i2++) if (INTRI(bx + x + i2 + 0.5f, by + y + j2 + 0.5f)) m[(y + j2) * bw + x + i2] = 255; continue; }
            if (w > 2 && g > 2) { a = CV(x, y); if (a == CV(x + w - 1, y) && a == CV(x, y + g - 1) && a == CV(x + w - 1, y + g - 1) && a == CV(x + w / 2, y + g / 2)) {
                for (j2 = 0; j2 < g; j2++) { if (all) FillMemory(m + (y + j2) * bw + x, w, a); else for (i2 = 0; i2 < w; i2++) if (INTRI(bx + x + i2 + 0.5f, by + y + j2 + 0.5f)) m[(y + j2) * bw + x + i2] = a; } continue; } }
            if (p->cov & 4) { int u, v2, ox = (bx + x) & 1, oy = (by + y) & 1; for (v2 = -oy; v2 < g; v2 += 2) for (u = -ox; u < w; u += 2) for (j2 = v2 < 0 ? 0 : v2; j2 < v2 + 2 && j2 < g; j2++) for (i2 = u < 0 ? 0 : u; i2 < u + 2 && i2 < w; i2++) if (all || INTRI(bx + x + i2 + 0.5f, by + y + j2 + 0.5f)) m[(y + j2) * bw + x + i2] = CV(x + i2, y + j2); continue; }
            for (j2 = 0; j2 < g; j2++) for (i2 = 0; i2 < w; i2++) if (all || INTRI(bx + x + i2 + 0.5f, by + y + j2 + 0.5f)) m[(y + j2) * bw + x + i2] = CV(x + i2, y + j2);
        }
    }
    slow("mask (own work)", tk, bw, bh); tr5(0x1000A, slot, bw << 16 | bh, x_mk[slot].tw << 16 | x_mk[slot].th, 0); x_mk[slot].pw = wpot(bw); x_mk[slot].ph = wpot(bh);
    {   X_PS ps = REAL(X_PS, OGL_glPixelStorei); typedef void (WINAPI *TG)(int, unsigned *);
        if (!x_mk[slot].tex) REAL(TG, OGL_glGenTextures)(1, &x_mk[slot].tex);
        rbind(0, x_mk[slot].tex); unit(0); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2801, 0x2600); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2800, 0x2600);
        ps(0x0CF5, 1); ps(0x0CF2, 0); ps(0x0CF3, 0); ps(0x0CF4, 0);
        if (x_mk[slot].tw != x_mk[slot].pw || x_mk[slot].th != x_mk[slot].ph || x_mk[slot].tk != 1) { REAL(X_TI, OGL_glTexImage2D)(0x0DE1, 0, 0x804B, x_mk[slot].pw, x_mk[slot].ph, 0, 0x1909, 0x1401, NULL); x_mk[slot].tw = x_mk[slot].pw; x_mk[slot].th = x_mk[slot].ph; x_mk[slot].tk = 1; } REAL(X_TS, OGL_glTexSubImage2D)(0x0DE1, 0, 0, 0, bw, bh, 0x1909, 0x1401, m);
        ps(0x0CF5, x_upack[0]); ps(0x0CF2, x_upack[1]); ps(0x0CF3, x_upack[2]); ps(0x0CF4, x_upack[3]); }
    VirtualFree(m, 0, MEM_RELEASE); x_mk[slot].key = h; x_mk[slot].used = ++x_tick; x_mk[slot].bx = bx; x_mk[slot].by = by; x_mk[slot].bw = bw; x_mk[slot].bh = bh; x_mk[slot].step = 1;
    { static LONG nl; if (InterlockedIncrement(&nl) <= 40) lprintf("gl32: mask %dx%d at %d,%d for program %u\r\n", bw, bh, bx, by, x_prog); }
    return slot;
}
/* A shader whose colour does not run evenly from corner to corner (gradients with stops): worked out at about 2000 places of the figure and put on it as a
 * texture that is smoothed in between. Kept like the masks: the same gradient again costs nothing. */
static int paint(GPR *p, const WORD *tri, int nt, int f, int l, const EVC *te)
{ KIND(C_GRAD);
    DWORD tk = GetTickCount(); float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, st = 1, o[4], v[40] = { 0 }; int i, j, k, t, n = 0, bx, by, W, H, slot = 0; DWORD h = 0x9E3779B9u; EVC e = *te; BYTE *m, *d;
    e.sig = 0;
    for (i = f; i <= l; i++) { if (x_v[i].wx < x0) x0 = x_v[i].wx; if (x_v[i].wx > x1) x1 = x_v[i].wx; if (x_v[i].wy < y0) y0 = x_v[i].wy; if (x_v[i].wy > y1) y1 = x_v[i].wy; }
    if (x0 < x_vp[0]) x0 = x_vp[0]; if (y0 < x_vp[1]) y0 = x_vp[1]; if (x1 > x_vp[0] + x_vp[2]) x1 = x_vp[0] + x_vp[2]; if (y1 > x_vp[1] + x_vp[3]) y1 = x_vp[1] + x_vp[3];
    bx = (int)floor_f(x0); by = (int)floor_f(y0); if (x1 - x0 < .5f || y1 - y0 < .5f) return -1;
    while ((x1 - bx) / st * ((y1 - by) / st) > 2000) st *= 1.2f;
    W = (int)-floor_f(-(x1 - bx) / st); H = (int)-floor_f(-(y1 - by) / st); if (W > 255) W = 255; if (H > 255) H = 255;
    for (i = 0; i < p->f->nv; i++) if (p->f->v[i].kind == 1) h = hmix(h, p->f->st + p->f->v[i].at, 4 * p->f->v[i].cn * p->f->v[i].cnt);
    for (i = 0; i < p->nfin; i++) n += p->f->v[p->fin[i]].cn;
    if (n > 40) n = 40;
    for (i = f; i <= l; i++) { h = hmix(h, &x_v[i].wx, 8); h = hmix(h, x_v[i].va, 4 * n); }
    h = hmix(h, &p, 4); h = hmix(h, x_vp, 16);
    for (i = 0; i < 32; i++) { if (x_mk[i].tex && x_mk[i].key == h) { x_mk[i].used = ++x_tick; return i; } if (x_mk[i].used < x_mk[slot].used) slot = i; }
    if (!(m = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (W + 1) * (H + 1) * 4))) return -1;
    for (j = 0; j < H; j++) for (i = 0; i < W; i++) {
        float X = bx + (i + .5f) * st, Y = by + (j + .5f) * st; int in = 0; if (X > x1 - 1) X = x1 - 1; if (X < x0 + .5f) X = x0 + .5f; if (Y > y1 - 1) Y = y1 - 1; if (Y < y0 + .5f) Y = y0 + .5f;
        for (t = 0; t + 2 < nt && !in; t += 3) {
            const GVX *A = &x_v[tri[t]], *B = &x_v[tri[t + 1]], *C = &x_v[tri[t + 2]]; float det = (B->wx - A->wx) * (C->wy - A->wy) - (C->wx - A->wx) * (B->wy - A->wy), a, b; if (fabs_f(det) < 1e-4f) continue;
            a = ((X - A->wx) * (C->wy - A->wy) - (C->wx - A->wx) * (Y - A->wy)) / det; b = ((B->wx - A->wx) * (Y - A->wy) - (X - A->wx) * (B->wy - A->wy)) / det; if (a < -1e-3f || b < -1e-3f || a + b > 1.001f) continue;
            for (k = 0; k < n; k++) v[k] = A->va[k] + a * (B->va[k] - A->va[k]) + b * (C->va[k] - A->va[k]); in = 1; }
        if (!in) continue;
        fsrun(p, v, X, Y, &e, o); d = m + (j * (W + 1) + i) * 4; for (k = 0; k < 4; k++) d[k] = (BYTE)(clamp01(o[k]) * 255 + .5f); }
    for (j = 0; j < H; j++) CopyMemory(m + (j * (W + 1) + W) * 4, m + (j * (W + 1) + W - 1) * 4, 4);
    CopyMemory(m + H * (W + 1) * 4, m + (H - 1) * (W + 1) * 4, (W + 1) * 4);
    slow("gradient (own work)", tk, W, H); x_mk[slot].pw = wpot(W + 1); x_mk[slot].ph = wpot(H + 1);
    {   X_PS ps = REAL(X_PS, OGL_glPixelStorei); typedef void (WINAPI *TG)(int, unsigned *);
        if (!x_mk[slot].tex) REAL(TG, OGL_glGenTextures)(1, &x_mk[slot].tex);
        rbind(0, x_mk[slot].tex); unit(0); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2801, 0x2601); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2800, 0x2601); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2802, 0x812F); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2803, 0x812F);
        ps(0x0CF5, 4); ps(0x0CF2, 0); ps(0x0CF3, 0); ps(0x0CF4, 0);
        if (x_mk[slot].tw != x_mk[slot].pw || x_mk[slot].th != x_mk[slot].ph || x_mk[slot].tk != 2) { REAL(X_TI, OGL_glTexImage2D)(0x0DE1, 0, 0x8058, x_mk[slot].pw, x_mk[slot].ph, 0, 0x1908, 0x1401, NULL); x_mk[slot].tw = x_mk[slot].pw; x_mk[slot].th = x_mk[slot].ph; x_mk[slot].tk = 2; } REAL(X_TS, OGL_glTexSubImage2D)(0x0DE1, 0, 0, 0, W + 1, H + 1, 0x1908, 0x1401, m);
        ps(0x0CF5, x_upack[0]); ps(0x0CF2, x_upack[1]); ps(0x0CF3, x_upack[2]); ps(0x0CF4, x_upack[3]); }
    HeapFree(GetProcessHeap(), 0, m); x_mk[slot].key = h; x_mk[slot].used = ++x_tick; x_mk[slot].bx = bx; x_mk[slot].by = by; x_mk[slot].bw = W; x_mk[slot].bh = H; x_mk[slot].step = st;
    { static LONG nl; if (InterlockedIncrement(&nl) <= 20) lprintf("gl32: gradient %dx%d at %d,%d, %dx%d places, for program %u\r\n", (int)(x1 - bx), (int)(y1 - by), bx, by, W, H, x_prog); }
    return slot;
}
static struct { BYTE bl, sc, dither; GLenum f[4]; int box[4]; float cc[4]; BYTE cm[4]; } x_st = { 0, 0, 1, { 1, 0, 1, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 1, 1, 1, 1 } };         /* what is handed on to the driver, to say it again to another context */
static unsigned x_dir; static int x_comp, x_dX, x_dY, x_R[4];   /* the framebuffer that is drawn straight into the window; whether its texture has been shown; pixel x,y of it is x + dX, dY - y there; the part of the window it covers */
#define BIG(w, h) ((w) * (h) > 200000)
static struct { int w, h, W, H, dX, dY, R[4], known, tries; } x_lrn[8]; static int x_nlrn;       /* where textures of that size went in a window of that size */
static int learnt(int w, int h, int W, int H, int add) { int i; for (i = 0; i < 8; i++) if (x_lrn[i].w == w && x_lrn[i].h == h && x_lrn[i].W == W && x_lrn[i].H == H) return i; if (!add) return -1; i = x_nlrn++ & 7; ZeroMemory(&x_lrn[i], sizeof x_lrn[0]); x_lrn[i].w = w; x_lrn[i].h = h; x_lrn[i].W = W; x_lrn[i].H = H; return i; }
static int flipped(void) { return x_dir && x_cur_fb == x_dir; }
static void fb_begin(int clear); static void winsize(int *w, int *h);
static DWORD x_filmt;                                       /* when a film was drawn last */
static DWORD x_fbh[2];                                      /* checksum of all that has been drawn into this small framebuffer */
static void dmg_op(DWORD h1, DWORD h2, float a, float b, float c, float d); static DWORD dmg_state(DWORD h); static void dmg_all(void); static int dmg_on(void);
static void emit(int f, int l, const WORD *ix, int n, int ntex, int msk, int video)      /* vertices f..l; textures on units 0.., the mask after them */
{ KIND(C_EMIT); tr5(0x10007, x_prog, x_cur_fb << 16 | (video ? 1 : 0) | (msk >= 0 ? 2 : 0), ntex ? x_bound[0] : 0, n);
    int k, i, tot = ntex + (msk >= 0); X_PTR vp = REAL(X_PTR, OGL_glVertexPointer), cp = REAL(X_PTR, OGL_glColorPointer), tp = REAL(X_PTR, OGL_glTexCoordPointer);
    if (msk >= 0) { for (i = f; i <= l; i++) { x_v[i].tc[ntex][0] = (x_v[i].wx - x_mk[msk].bx) / (x_mk[msk].pw * x_mk[msk].step); x_v[i].tc[ntex][1] = (x_v[i].wy - x_mk[msk].by) / (x_mk[msk].ph * x_mk[msk].step); } rbind(ntex, x_mk[msk].tex); }
    if (flipped()) dmg_all();
    else if (x_cur_fb ? x_fbdrawn == 1 : dmg_on()) {
        DWORD h = 0x811C9DC5, g = 0x01234567; float a = 1e9f, b = 1e9f, c = -1e9f, d = -1e9f;
        for (i = f; i <= l; i++) { h = hmix(h, x_v[i].pos, 16); h = hmix(h, x_v[i].col, 16); for (k = 0; k < tot; k++) h = hmix(h, x_v[i].tc[k], 8); if (x_v[i].wx < a) a = x_v[i].wx; if (x_v[i].wx > c) c = x_v[i].wx; if (x_v[i].wy < b) b = x_v[i].wy; if (x_v[i].wy > d) d = x_v[i].wy; }
        h = hmix(h, ix, 2 * n); if (msk >= 0) g = hmix(g, &x_mk[msk].key, sizeof x_mk[msk].key);
        for (k = 0; k < ntex && k < 3; k++) { unsigned t = x_real[k]; g = hmix(g, &t, 4); if (t < GX_TEX) g = hmix(g, &x_ts[t], 4); }
        g = hmix(g, &video, 4); g = hmix(g, &x_env, sizeof x_env); if (video) { g = hmix(g, x_yuv.b, sizeof x_yuv.b); g = hmix(g, x_yuv.A, sizeof x_yuv.A); }
        if (x_cur_fb) { g = dmg_state(g); x_fbh[0] = hmix(x_fbh[0], &h, 4); x_fbh[1] = hmix(x_fbh[1], &g, 4); } else dmg_op(h, dmg_state(g), a, b, c, d); }
    if (flipped()) for (i = f; i <= l; i++) x_v[i].pos[1] = -x_v[i].pos[1];
    for (k = 3; k >= 0; k--) { if (!r_act && k) continue; ton(k, k < tot); if (r_cact) r_cact(0x84C0 + k); if (k < tot) { REAL(T_E, OGL_glEnableClientState)(0x8078); tp(2, 0x1406, sizeof(GVX), x_v[0].tc[k]); } else REAL(T_E, OGL_glDisableClientState)(0x8078); }
    if (video != x_fson) { if (video) REAL(T_E, OGL_glEnable)(0x8920); else REAL(T_E, OGL_glDisable)(0x8920); x_fson = video; }
    REAL(T_E, OGL_glEnableClientState)(0x8074); vp(4, 0x1406, sizeof(GVX), x_v[0].pos); REAL(T_E, OGL_glEnableClientState)(0x8076); cp(4, 0x1406, sizeof(GVX), x_v[0].col);
    { DWORD t0 = GetTickCount(); REAL(X_DE, OGL_glDrawElements)(4, n, 0x1403, ix); slow("draw", t0, ntex, msk); } unit(0);
}
static void draw(int nv, int ni)                            /* x_v[0..nv-1] still without values: x_v[i].va, pos set; triangles in x_ix */
{ KIND(C_DRAW);
    GPR *p = gpr(x_prog); EVC e; float o[4], z[4]; int i, k, u, ntex = 0, un[3] = { 0 }, video = 0, f; static LONG nfr;
    ZeroMemory(&e, sizeof e);
    x_du = p->dith >= 0 ? (int)p->f->st[p->f->v[p->dith].at] & 7 : -1;
    for (i = 0; i < p->nsmp; i++) un[ntex++] = (int)p->f->st[p->f->v[p->smp[i]].at] & 7;
    if (ntex >= 3 && x_usefs) video = 1, x_filmt = GetTickCount(); else if (ntex > 1) { if (!p->warned) { p->warned = 1; XW("gl32: program %u with %d textures: only the first is drawn\r\n", x_prog, p->nsamp); logsrc(x_sh[p->fs].src ? x_sh[p->fs].src : "(shader deleted)"); } ntex = 1; }
    for (k = 0; k < ntex; k++) { unsigned t = x_bound[un[k]]; if (!t || t >= GX_TEX || !x_tx[t].w) { XW("gl32: program %u: no texture on unit %d\r\n", x_prog, un[k]); return; } }
    for (k = 0; k < ntex; k++) if (x_tx[x_bound[un[k]]].fresh) { static LONG n; if (InterlockedIncrement(&n) <= 20) lprintf("gl32: program %u draws from texture %u (%dx%d) with nothing in it\r\n", x_prog, x_bound[un[k]], x_tx[x_bound[un[k]]].w, x_tx[x_bound[un[k]]].h); }
    if (x_fbdrawn == 2) return;
    e.noclamp = 1; texels(&e, 1, 1, 1, 1);                  /* coordinates */
    if (ntex) for (i = 0; i < nv; i++) { fsrun(p, x_v[i].va, x_v[i].wx, x_v[i].wy, &e, o); for (k = 0; k < ntex; k++) { unsigned t = x_bound[un[k]]; x_v[i].tc[k][0] = e.tc[un[k]][0] * x_tx[t].w / PW(t); x_v[i].tc[k][1] = (x_tx[t].vf ? 1 - e.tc[un[k]][1] : e.tc[un[k]][1]) * x_tx[t].h / PH(t); } }
    e.noclamp = 0;
    if (!x_cur_fb && ntex == 1 && BIG(x_tx[x_bound[un[0]]].w, x_tx[x_bound[un[0]]].h)) {      /* a large texture put in the window: where? */
        unsigned t = x_bound[un[0]]; int W, H, j, ok = 1; float ox = 0, oy = 0, R[4] = { 1e9f, 1e9f, -1e9f, -1e9f }; winsize(&W, &H);
        for (j = 1; j < GX_FB && !(x_fb[j].used && x_fb[j].tex == t); j++) ;
        if (j < GX_FB) {
            for (i = 0; i < nv; i++) { float a = x_v[i].wx - x_v[i].tc[0][0] * PW(t), b = x_v[i].wy + x_v[i].tc[0][1] * PH(t); if (!i) { ox = a; oy = b; } else if (fabs_f(a - ox) > 0.7f || fabs_f(b - oy) > 0.7f) ok = 0;
                if (x_v[i].wx < R[0]) R[0] = x_v[i].wx; if (x_v[i].wx > R[2]) R[2] = x_v[i].wx; if (x_v[i].wy < R[1]) R[1] = x_v[i].wy; if (x_v[i].wy > R[3]) R[3] = x_v[i].wy; }
            i = learnt(x_tx[t].w, x_tx[t].h, W, H, 1);
            if (ok) { int dX = (int)floor_f(ox + 0.5f), dY = (int)floor_f(oy + 0.5f); if (!x_lrn[i].known || x_lrn[i].dX != dX || x_lrn[i].dY != dY || x_lrn[i].R[1] != (int)floor_f(R[1] + 0.5f)) { static LONG n; if (InterlockedIncrement(&n) <= 20) lprintf("gl32: framebuffer %d (%dx%d) goes to %d,%d in the window from now on\r\n", j, x_tx[t].w, x_tx[t].h, dX, dY); } x_lrn[i].dX = dX; x_lrn[i].dY = dY; for (k = 0; k < 4; k++) x_lrn[i].R[k] = (int)floor_f(R[k] + 0.5f); x_lrn[i].known = 1; }
            else if (x_dir) { x_lrn[i].known = 0; x_lrn[i].tries = 99; XW("gl32: framebuffer %d is no longer shown one to one\r\n", j); }
            if (x_dir && x_fb[x_dir].tex == t) { x_comp = 1; x_windrawn = 1; return; }
        }
    }
    if (!x_cur_fb && x_dir && !x_comp) {                    /* before it is shown: what lies under it would only spoil it */
        float a = 1e9f, b = 1e9f, c = -1e9f, d = -1e9f; for (i = 0; i < nv; i++) { if (x_v[i].wx < a) a = x_v[i].wx; if (x_v[i].wx > c) c = x_v[i].wx; if (x_v[i].wy < b) b = x_v[i].wy; if (x_v[i].wy > d) d = x_v[i].wy; }
        if (a < x_R[2] - 1 && c > x_R[0] + 1 && b < x_R[3] - 1 && d > x_R[1] + 1) return; }
    for (f = 0; f < ni;) {                                  /* one connected figure at a time where the shader depends on the place; else all */
        int g = ni, lo = 0, hi = nv - 1, m = -1; float cx = 0, cy = 0, cva[40]; ZeroMemory(cva, sizeof cva);
        if (p->cov) {
            lo = nv; hi = -1;
            for (g = f; g < ni; g += 3) { int a = x_ix[g], b = x_ix[g + 1], c = x_ix[g + 2], mn = a < b ? a : b, mx = a > b ? a : b; if (c < mn) mn = c; if (c > mx) mx = c; if (hi >= 0 && (mn > hi || mx < lo)) break; if (mn < lo) lo = mn; if (mx > hi) hi = mx; }
            for (i = lo; i <= hi; i++) { cx += x_v[i].wx; cy += x_v[i].wy; for (k = 0; k < 40; k++) cva[k] += x_v[i].va[k]; }
            { float q = 1.0f / (hi - lo + 1); cx *= q; cy *= q; for (k = 0; k < 40; k++) cva[k] *= q; }
            if (p->rrect) { const float *r = p->f->st + p->f->v[p->u_rect].at, *fl = p->f->st + p->f->v[p->u_flip].at; float sy = (r[1] + r[3]) / 2; cx = (r[0] + r[2]) / 2; if (fl[1] != 0) cy = (sy - fl[0]) / fl[1]; }
        }
        if (video) {
            if (x_yuv.prog != x_prog || x_yuv.serial != p->serial) {
                texels(&e, .5f, .5f, .5f, 1); fsrun(p, p->cov ? cva : x_v[lo].va, p->cov ? cx : 0, p->cov ? cy : 0, &e, x_yuv.b);
                for (k = 0; k < 3; k++) { texels(&e, .5f, .5f, .5f, 1); e.tv[un[k]][0] = .6f; e.sig = 0; fsrun(p, p->cov ? cva : x_v[lo].va, p->cov ? cx : 0, p->cov ? cy : 0, &e, o); for (i = 0; i < 4; i++) x_yuv.A[k][i] = (o[i] - x_yuv.b[i]) * 10; }
                x_yuv.prog = x_prog; x_yuv.serial = p->serial;
                { static LONG nl; if (InterlockedIncrement(&nl) <= 3) for (k = 0; k < 3; k++) lprintf("gl32: video matrix %d: %d %d %d /1000 (grey %d)\r\n", k, (int)(x_yuv.A[k][0] * 1000), (int)(x_yuv.A[k][1] * 1000), (int)(x_yuv.A[k][2] * 1000), (int)(x_yuv.b[k] * 1000)); }
            }
            texels(&e, .5f, .5f, .5f, 1);
        } else {
            int opaque = 0;
            for (i = lo; i <= hi; i++) {
                const float *va = p->cov ? cva : x_v[i].va; float X = p->cov ? cx : x_v[i].wx, Y = p->cov ? cy : x_v[i].wy;
                if (p->cov && i > lo) { for (k = 0; k < 4; k++) x_v[i].col[k] = x_v[lo].col[k]; continue; }
                texels(&e, 1, 1, 1, 1); fsrun(p, va, X, Y, &e, o);
                if (ntex && i == lo) { texels(&e, 0, 0, 0, 0); fsrun(p, va, X, Y, &e, z); if (z[3] > .5f) opaque = 1; else if (z[0] + z[1] + z[2] > .02f && !p->warned) { p->warned = 1; XW("gl32: program %u adds a colour: not drawn exactly\r\n", x_prog); } }
                if (p->cov & 4) { int j; float q[4]; for (j = lo; j <= hi; j++) { fsrun(p, x_v[j].va, x_v[j].wx, x_v[j].wy, &e, q); if (q[3] > o[3]) for (k = 0; k < 4; k++) o[k] = q[k]; } }
                for (k = 0; k < 4; k++) x_v[i].col[k] = clamp01(o[k]);
            }
            if (ntex) { if (x_env != opaque) { typedef void (WINAPI *TE)(GLenum, GLenum, int); TE te = REAL(TE, OGL_glTexEnvi); unit(0); if (opaque) { te(0x2300, 0x2200, 0x8570); te(0x2300, 0x8571, 0x2100); te(0x2300, 0x8572, 0x1E01); te(0x2300, 0x8588, 0x8577); te(0x2300, 0x8598, 0x0302); } else te(0x2300, 0x2200, 0x2100); x_env = opaque; } }
            texels(&e, 1, 1, 1, 1);
        }
        if (p->grad && !video) { if ((m = paint(p, x_ix + f, g - f, lo, hi, &e)) < 0) { f = g; continue; } for (i = lo; i <= hi; i++) for (k = 0; k < 4; k++) x_v[i].col[k] = 1; }
        else if (p->cov) m = mask(p, x_ix + f, g - f, lo, hi, cva, cx, cy, &e);
        for (k = 0; k < ntex; k++) rbind(k, x_bound[un[k]]);
        if (video) {
            float c[6][4]; ZeroMemory(c, sizeof c);
            for (k = 0; k < 3; k++) { float a = x_yuv.A[0][k]; c[0][k] = clamp01(a > .01f ? .5f - x_yuv.b[k] / a : 0); c[1][k] = clamp01(a / 4); c[2][k] = clamp01(x_yuv.A[1][k] / 4); c[3][k] = clamp01(-x_yuv.A[1][k] / 4); c[4][k] = clamp01(x_yuv.A[2][k] / 4); c[5][k] = clamp01(-x_yuv.A[2][k] / 4); }
            yuvshader(m >= 0); for (k = 0; k < 6; k++) r_k(0x8941 + k, c[k]);
        }
        emit(lo, hi, x_ix + f, g - f, ntex, m, video); f = g;
    }
    (void)u; (void)nfr;
}
static void elements(GLenum mode, int n, const WORD *map, int nv)      /* map: vertex numbers in drawing order (into x_v), to triangles */
{
    int i, k = 0; (void)nv;
    if (mode == 4) for (i = 0; i + 2 < n && k < GVMAX * 3 - 3; i += 3) { x_ix[k++] = map[i]; x_ix[k++] = map[i + 1]; x_ix[k++] = map[i + 2]; }
    else if (mode == 5) for (i = 0; i + 2 < n && k < GVMAX * 3 - 3; i++) { x_ix[k++] = map[i + (i & 1)]; x_ix[k++] = map[i + 1 - (i & 1)]; x_ix[k++] = map[i + 2]; }
    else if (mode == 6) for (i = 1; i + 1 < n && k < GVMAX * 3 - 3; i++) { x_ix[k++] = map[0]; x_ix[k++] = map[i]; x_ix[k++] = map[i + 1]; }
    else { XW("gl32: drawing mode %u\r\n", mode); return; }
    if (k) draw(nv, k);
}
static WORD x_map[GVMAX * 3];
static int ready(void) { GPR *p = gpr(x_prog); once(); if (!p || !p->linked) { XW("gl32: draw without a usable program (%u)\r\n", x_prog); return 0; } fb_begin(0); return 1; }
static void WINAPI y_glDrawArrays(GLenum mode, int first, int n)
{
    int i, s = 0, step = mode == 4 ? GVMAX / 3 * 3 : GVMAX; if (n <= 0 || !ready()) return;
    if (n > GVMAX && mode != 4) { XW("gl32: %d vertices\r\n", n); n = GVMAX; }
    for (; s < n; s += step) { int m = n - s < step ? n - s : step; for (i = 0; i < m; i++) { vsrun(gpr(x_prog), first + s + i, &x_v[i]); x_map[i] = i; } elements(mode, m, x_map, m); }
}
static void WINAPI y_glDrawElements(GLenum mode, int n, GLenum ty, const void *p)
{
    const BYTE *b = p; DWORD lim = 0xFFFFFFFF; int s = 0, sz = ty == 0x1401 ? 1 : ty == 0x1403 ? 2 : 4; if (n <= 0 || !ready()) return;
    if (x_ebuf) { if (!x_bf[x_ebuf].p) return; lim = x_bf[x_ebuf].n; if ((DWORD)(ULONG_PTR)p + n * sz > lim) { XW("gl32: indices outside their buffer\r\n"); return; } b = x_bf[x_ebuf].p + (ULONG_PTR)p; }
    while (s < n) {                                         /* as many whole triangles as fit; each vertex once */
        static short slot[4096]; static DWORD key[4096]; int k = 0, nv = 0; FillMemory(slot, sizeof slot, 0xFF);
        for (; s < n && k < GVMAX * 3 - 3; s++) {
            DWORD ix = sz == 1 ? b[s] : sz == 2 ? ((const WORD *)b)[s] : ((const DWORD *)b)[s], h = ix & 4095; if (mode == 4 && k % 3 == 0 && nv > GVMAX - 3) break; if (nv >= GVMAX) { s = n; break; }
            while (slot[h] >= 0 && key[h] != ix) h = (h + 1) & 4095;
            if (slot[h] < 0) { slot[h] = nv; key[h] = ix; vsrun(gpr(x_prog), ix, &x_v[nv++]); }
            x_map[k++] = slot[h];
        }
        elements(mode, k, x_map, nv); if (mode != 4) break;
    }
}
static void WINAPI y_glVertexAttribDivisor(unsigned i, unsigned d) { if (i < 16) x_at[i].div = d; }
static void WINAPI y_glDrawArraysInstanced(GLenum m, int f, int n, int k) { for (x_inst = 0; (int)x_inst < k; x_inst++) y_glDrawArrays(m, f, n); x_inst = 0; }
static void WINAPI y_glDrawElementsInstanced(GLenum m, int n, GLenum t, const void *p, int k) { for (x_inst = 0; (int)x_inst < k; x_inst++) y_glDrawElements(m, n, t, p); x_inst = 0; }
static void WINAPI y_glDrawRangeElements(GLenum mode, unsigned a, unsigned b, int n, GLenum ty, const void *p) { (void)a; (void)b; y_glDrawElements(mode, n, ty, p); }

/* ------------------------------------------------------------------ framebuffers: drawn at the lower left of the back buffer, then copied into the texture */
/* A large framebuffer (Chromium: the whole page, for effects that read what is behind them) is not copied to and fro: copies of it take a second
 * per picture. The first time it goes the slow way and the layer notes where its texture is put in the window; from then on it is drawn there at
 * once, upside down as it will be shown (x_dir), and the drawing of its texture is left out. */
static void vs(void)                                        /* viewport and scissor as they are for where we draw */
{
    if (x_cur_fb && x_fbdrawn == 1) {                       /* a texture at the lower left: never outside it (a clear would be) */
        unsigned t = x_fb[x_cur_fb].tex; int a = 0, b = 0, c = x_tx[t].w, d = x_tx[t].h, k = x_tx[t].sh, z = (1 << k) - 1; if (x_vp[2]) REAL(T_4I, OGL_glViewport)(x_vp[0] >> k, x_vp[1] >> k, (x_vp[2] + z) >> k, (x_vp[3] + z) >> k);
        if (x_st.sc) { if (x_st.box[0] > a) a = x_st.box[0]; if (x_st.box[1] > b) b = x_st.box[1]; if (x_st.box[0] + x_st.box[2] < c) c = x_st.box[0] + x_st.box[2]; if (x_st.box[1] + x_st.box[3] < d) d = x_st.box[1] + x_st.box[3]; if (c < a) c = a; if (d < b) d = b; }
        a >>= k; b >>= k; c = (c + z) >> k; d = (d + z) >> k;
        REAL(T_E, OGL_glEnable)(0x0C11); REAL(T_4I, OGL_glScissor)(a, b, c - a, d - b); return; }
    if (!flipped()) { if (x_vp[2]) REAL(T_4I, OGL_glViewport)(x_vp[0], x_vp[1], x_vp[2], x_vp[3]); if (x_st.box[2]) REAL(T_4I, OGL_glScissor)(x_st.box[0], x_st.box[1], x_st.box[2], x_st.box[3]); if (x_st.sc) REAL(T_E, OGL_glEnable)(0x0C11); else REAL(T_E, OGL_glDisable)(0x0C11); return; }
    {   int a = x_R[0], b = x_R[1], c = x_R[2], d = x_R[3]; REAL(T_4I, OGL_glViewport)(x_vp[0] + x_dX, x_dY - x_vp[1] - x_vp[3], x_vp[2], x_vp[3]);
        if (x_st.sc) { int e = x_st.box[0] + x_dX, f = x_dY - x_st.box[1] - x_st.box[3], g = e + x_st.box[2], h = f + x_st.box[3]; if (e > a) a = e; if (f > b) b = f; if (g < c) c = g; if (h < d) d = h; }
        if (c < a) c = a; if (d < b) d = b; REAL(T_E, OGL_glEnable)(0x0C11); REAL(T_4I, OGL_glScissor)(a, b, c - a, d - b); }
}
/* What has changed since the picture before. ATI's Windows 98 driver puts the whole picture on the screen once for every rectangle of the window's
 * visible part (tools/glcover.c, 1080x800: 3.4 ms alone, 8.7 under a window, 61 under one with round corners = 16 rectangles). It knows
 * glAddSwapHintRectWIN: only that part is shown then. So each step of the drawing is noted (a checksum of all that goes into it, and where it
 * falls), and compared with the last picture of that window. Used only while something lies over the window; everything is shown when
 * the visible part has changed, when no step differs (somebody wants to see it again), and once a second. */
#define DMG_N 600
typedef struct { DWORD h1, h2; short a, b, c, d; } DOP;
static struct { HWND w; DOP *op[2]; int n[2], cur, all, had, hinted, cpu, c[4]; HRGN rg; DWORD full; } x_dg[8]; static int x_dgi = -1, x_dgon = -1; static DWORD x_dgms = 1000;       /* GFXEX_HINT: 0 = always everything, else after how many ms everything is shown (tests) */ static void (WINAPI *r_hint)(int, int, int, int);
static HWND dcwin(HDC dc); static int dmg_on(void) { if (x_dgon < 0) { char b[8]; int k; DWORD v = 0; if (GetEnvironmentVariableA("GFXEX_HINT", b, 8) - 1 < 7) { for (k = 0; b[k] >= '0' && b[k] <= '9'; k++) v = v * 10 + b[k] - '0'; x_dgms = v; } x_dgon = x_dgms != 0 && win9x() && (r_hint = rp("glAddSwapHintRectWIN")) != NULL; lprintf("gl32: only the changed part is shown while a window is covered: %s\r\n", x_dgon ? "yes" : "no"); } return x_dgon; }
static int dmg_win(void)
{
    typedef HDC (WINAPI *T_DC)(void); HWND w; int i, f = -1; if (!dmg_on() || x_lw) return -1; w = dcwin(REAL(T_DC, OGL_wglGetCurrentDC)()); if (!w) return -1;
    if (x_dgi >= 0 && x_dg[x_dgi].w == w) return x_dgi;
    for (i = 0; i < 8; i++) { if (x_dg[i].w == w) return x_dgi = i; if (f < 0 && (!x_dg[i].w || !IsWindow(x_dg[i].w))) f = i; }
    if (f < 0) return -1;
    if (!x_dg[f].op[0]) { BYTE *m = VirtualAlloc(NULL, 2 * DMG_N * sizeof(DOP), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!m) return -1; x_dg[f].op[0] = (DOP *)m; x_dg[f].op[1] = (DOP *)m + DMG_N; x_dg[f].rg = CreateRectRgn(0, 0, 0, 0); }
    x_dg[f].w = w; x_dg[f].n[0] = x_dg[f].n[1] = 0; x_dg[f].all = 1; x_dg[f].had = x_dg[f].hinted = 0; return x_dgi = f;
}
static void dmg_all(void) { int i = dmg_win(); if (i >= 0) x_dg[i].all = 1; }
static DWORD dmg_state(DWORD h) { h = hmix(h, &x_st.bl, 1); h = hmix(h, x_st.f, sizeof x_st.f); h = hmix(h, x_st.cm, sizeof x_st.cm); h = hmix(h, &x_st.sc, 1); if (x_st.sc) h = hmix(h, x_st.box, sizeof x_st.box); return hmix(h, x_vp, sizeof x_vp); }
static void dmg_op(DWORD h1, DWORD h2, float a, float b, float c, float d)
{
    int i = dmg_win(); DOP *o; if (i < 0) return; if (x_dg[i].n[x_dg[i].cur] >= DMG_N) { x_dg[i].all = 1; return; }
    if (x_st.sc) { if (a < x_st.box[0]) a = x_st.box[0]; if (b < x_st.box[1]) b = x_st.box[1]; if (c > x_st.box[0] + x_st.box[2]) c = x_st.box[0] + x_st.box[2]; if (d > x_st.box[1] + x_st.box[3]) d = x_st.box[1] + x_st.box[3]; }
    if (a < -2) a = -2; if (b < -2) b = -2; if (c > 8000) c = 8000; if (d > 8000) d = 8000; if (c < a) c = a; if (d < b) d = b;
    o = &x_dg[i].op[x_dg[i].cur][x_dg[i].n[x_dg[i].cur]++]; o->h1 = h1; o->h2 = h2; o->a = (short)a - 1; o->b = (short)b - 1; o->c = (short)c + 2; o->d = (short)d + 2;
}
static void dmg_clear(GLenum m) { DWORD h = hmix(0x9E3779B9, &m, 4); h = hmix(h, x_st.cc, sizeof x_st.cc); if (dmg_on()) dmg_op(h, dmg_state(0x5A5A5A5A), 0, 0, 8000, 8000); }
static int has_area(void);
static int showcpu(void) { static int m = -1; if (m < 0) { char b[4]; m = !(GetEnvironmentVariableA("GFXEX_SHOWCPU", b, 4) == 1 && b[0] == '0'); } return m; }
/* the picture is complete, the program swaps next */
static void dmg_done(void)
{
    typedef HDC (WINAPI *T_DC)(void); static int (WINAPI *rr)(HDC, HRGN, int); int i = dmg_win(), W, H, n, o, p = 0, q = 0, k, full, c[4] = { 32000, 32000, -32000, -32000 }; HRGN g; DOP *a, *b; DWORD z, now = GetTickCount(); if (i < 0) return;
    if (!rr) rr = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "GetRandomRgn");
    g = CreateRectRgn(0, 0, 0, 0); k = rr ? rr(REAL(T_DC, OGL_wglGetCurrentDC)(), g, 4) : 0; z = k > 0 ? GetRegionData(g, 0, NULL) : 0; z = z > sizeof(RGNDATAHEADER) ? (z - sizeof(RGNDATAHEADER)) / sizeof(RECT) : 0;
    full = x_dg[i].all || !x_dg[i].had || k <= 0 || !EqualRgn(g, x_dg[i].rg) || now - x_dg[i].full > x_dgms; CombineRgn(x_dg[i].rg, g, NULL, RGN_COPY); DeleteObject(g);
    a = x_dg[i].op[x_dg[i].cur]; n = x_dg[i].n[x_dg[i].cur]; b = x_dg[i].op[!x_dg[i].cur]; o = x_dg[i].n[!x_dg[i].cur];
    winsize(&W, &H); x_dg[i].cpu = 0;
    if (z > 1 && !full) {
        while (p < n && p < o && a[p].h1 == b[p].h1 && a[p].h2 == b[p].h2) p++;
        while (q < n - p && q < o - p && a[n - 1 - q].h1 == b[o - 1 - q].h1 && a[n - 1 - q].h2 == b[o - 1 - q].h2) q++;
#define DU(x) { if ((x).a < c[0]) c[0] = (x).a; if ((x).b < c[1]) c[1] = (x).b; if ((x).c > c[2]) c[2] = (x).c; if ((x).d > c[3]) c[3] = (x).d; }
        if (x_stat > 0) { static int nd; if (nd++ < 60) { lprintf("stat %d steps (before %d), different %d..%d:", n, o, p, n - q); for (k = p; k < n - q && k < p + 60; k++) if (n != o || a[k].h1 != b[k].h1 || a[k].h2 != b[k].h2) lprintf(" %d%s%s[%d,%d %dx%d]", k, n == o && a[k].h1 != b[k].h1 ? "g" : "", n == o && a[k].h2 != b[k].h2 ? "s" : "", a[k].a, a[k].b, a[k].c - a[k].a, a[k].d - a[k].b); lputs("\r\n"); } }
        if (n == o) { for (k = p; k < n - q; k++) if (a[k].h1 != b[k].h1 || a[k].h2 != b[k].h2) { DU(a[k]) DU(b[k]) } } else { for (k = p; k < n - q; k++) DU(a[k]) for (k = p; k < o - q; k++) DU(b[k]) }
        if (c[0] < 0) c[0] = 0; if (c[1] < 0) c[1] = 0; if (c[2] > W) c[2] = W; if (c[3] > H) c[3] = H;
        if (c[2] <= c[0] || c[3] <= c[1]) full = 1;
    }
    if (z > 1 && full) c[0] = c[1] = 0, c[2] = W, c[3] = H;
    /* The driver takes 3.4 ms for 1080x800 and each rectangle, hint or not when the window has a drawing area of its own (a bubble with round corners: 33 rectangles, 112 ms for
     * every picture of a small animation, 2027-01-01; YouTube did not come up). Reading the changed part and giving it to GDI, which knows what is covered, takes 15 times as
     * long as the driver needs for the same part once. GFXEX_SHOWCPU=0: not. */
    if (z > 1 && has_area() && showcpu() && (double)(c[2] - c[0]) * (c[3] - c[1]) * 15 < (double)z * W * H) { x_dg[i].cpu = 1; CopyMemory(x_dg[i].c, c, sizeof c); if (full) x_dg[i].full = now; }
    else if (z > 1 && !full) { r_hint(c[0], c[1], c[2] - c[0], c[3] - c[1]); x_dg[i].hinted = 1; { static LONG nl; if (InterlockedIncrement(&nl) <= 12) lprintf("gl32: window %08lx, %lu visible rectangles: shown %d,%d %dx%d of %dx%d\r\n", (DWORD)(ULONG_PTR)x_dg[i].w, z, c[0], c[1], c[2] - c[0], c[3] - c[1], W, H); } }
    else { if (x_dg[i].hinted) r_hint(0, 0, W, H); x_dg[i].hinted = 0; x_dg[i].full = now; }     /* a hint of a picture that was not swapped would still count */
    x_dg[i].cur = !x_dg[i].cur; x_dg[i].n[x_dg[i].cur] = 0; x_dg[i].all = 0; x_dg[i].had = 1;
}
static struct { unsigned tex; int pw, ph, w, h; } x_sv;                        /* the framebuffer to read from; the part of the window's picture put aside */
/* texture t (part s0,t0..s1,t1) over x0,y0..x1,y1 of a W x H area at the lower left of the back buffer, as it is */
static void restate(void);
static void quad(unsigned t, float s0, float t0, float s1, float t1, float x0, float y0, float x1, float y1, int W, int H)
{ KIND(C_FB);
    typedef void (WINAPI *TV)(void); typedef void (WINAPI *T2)(float, float); typedef void (WINAPI *TE)(GLenum, GLenum, int); typedef void (WINAPI *TM)(BYTE, BYTE, BYTE, BYTE); T2 tc = REAL(T2, OGL_glTexCoord2f), vx = REAL(T2, OGL_glVertex2f); int k;
    /* state by state and restate() afterwards: glPushAttrib / glPopAttrib of the texture state makes ATI's Windows 98 driver draw in software from then on */
    once(); if (r_act) for (k = 3; k > 0; k--) ton(k, 0);
    REAL(T_E, OGL_glDisable)(0x8920); x_fson = 0;
    rbind(0, t); ton(0, 1); unit(0); REAL(TE, OGL_glTexEnvi)(0x2300, 0x2200, 0x1E01); REAL(T_E, OGL_glDisable)(0x0BE2); REAL(T_E, OGL_glDisable)(0x0C11); REAL(TM, OGL_glColorMask)(1, 1, 1, 1); REAL(T_4I, OGL_glViewport)(0, 0, W, H);
    x0 = x0 * 2 / W - 1; x1 = x1 * 2 / W - 1; y0 = y0 * 2 / H - 1; y1 = y1 * 2 / H - 1;
    REAL(T_E, OGL_glBegin)(7); tc(s0, t0); vx(x0, y0); tc(s1, t0); vx(x1, y0); tc(s1, t1); vx(x1, y1); tc(s0, t1); vx(x0, y1); { DWORD tk = GetTickCount(); REAL(TV, OGL_glEnd)(); slow("quad", tk, W, H); }
    restate();
}
/* The drawing area. ATI's Windows 98 driver loses its command buffers when a window that is drawn into changes its size while pictures are copied out
 * of it (every framebuffer here): after 3 to 9 changes it waits for one for ever (tools/glresize.c; Chromium: after eight films in full screen). A window that
 * keeps its size is fine, so the program's window gets a child as large as the screen, for good. Its lower edge stays at the window's lower edge, from where
 * OpenGL counts, and the window cuts the rest off. It is disabled: the mouse goes to the program's window. It belongs to a thread of its own that does nothing
 * but answer Windows, as the thread that draws does not. Only when the host lets the layer show the picture (GfxExShow).
 * There is one area, with one context, for all windows: a second one does not fit on a card with 32 MB, and two contexts are the way copied textures lose parts.
 * The window in front has it. Another one is drawn in the same back buffer, read back and shown with GDI, as menus are. When a window goes, the area waits in a
 * hidden one: a hook tells it in time.
 * Nobody waits for the area: SetParent waits for the threads of both windows, and those may wait for the one that draws. A window that comes to the front shows its first picture
 * the way of the others, then the area is asked to come (it does not wipe what is there), and the pictures from then on are drawn in it. */
#define FA_TO (WM_USER + 2)
#define FA_DYING (WM_USER + 3)      /* a window is about to be destroyed: the area out of it, and not into it any more */
static struct { HWND w; DWORD t; } fa_dead[8]; static int fa_ndead;
static HWND fa_area, fa_home; static HDC fa_adc;
static const char FA_C[] = "GfxExArea"; static DWORD fa_tid; static HANDLE fa_done; typedef struct { HWND parent, c; int w, h, y; } FAR_;
static LRESULT CALLBACK fa_proc(HWND w, UINT m, WPARAM a, LPARAM b) { if (m == WM_NCHITTEST) return HTTRANSPARENT; if (m == WM_ERASEBKGND) return 1; if (m == WM_PAINT) { ValidateRect(w, NULL); return 0; }
    if (m == FA_DYING) { fa_dead[fa_ndead & 7].w = (HWND)a; fa_dead[fa_ndead++ & 7].t = GetTickCount(); if (GetParent(w) == (HWND)a) SetParent(w, fa_home); return 0; }
    if (m == FA_TO) { HWND p = b ? (HWND)b : fa_home, old = GetParent(w); int i; for (i = 0; i < 8; i++) if (b && fa_dead[i].w == p && GetTickCount() - fa_dead[i].t < 5000) return 0; i = GetParent(w) != p; if (i) SetParent(w, p); SetWindowPos(w, HWND_TOP, 0, (int)a, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOCOPYBITS);
        if (i && old && old != fa_home) InvalidateRect(old, NULL, FALSE);
        if (i && b) InvalidateRect(p, NULL, FALSE);      /* a picture that was on its way came under the area */
        return GetParent(w) == p; }
    return DefWindowProcA(w, m, a, b); }
static DWORD WINAPI fa_thread(LPVOID z)
{
    MSG m; WNDCLASSA c; (void)z; PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE); ZeroMemory(&c, sizeof c); c.style = CS_OWNDC; c.lpfnWndProc = fa_proc; c.hInstance = GetModuleHandleA(NULL); c.lpszClassName = FA_C; RegisterClassA(&c); fa_home = CreateWindowExA(0, FA_C, "", WS_POPUP, 0, 0, 1, 1, NULL, NULL, c.hInstance, NULL); SetEvent(fa_done);
    while (GetMessageA(&m, NULL, 0, 0) > 0) if (!m.hwnd && m.message == WM_USER + 1) { FAR_ *q = (FAR_ *)m.lParam; q->c = CreateWindowExA(WS_EX_NOPARENTNOTIFY, FA_C, "", WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_CLIPSIBLINGS, 0, q->y, q->w, q->h, q->parent, NULL, GetModuleHandleA(NULL), NULL); SetEvent(fa_done); } else DispatchMessageA(&m);
    return 0;
}
static HWND fa_make(HWND w)
{
    static FAR_ q; RECT z; HANDLE t; if (!GetClientRect(w, &z)) return NULL;
    if (!fa_tid) { fa_done = CreateEventA(NULL, FALSE, FALSE, NULL); t = CreateThread(NULL, 0x10000, fa_thread, NULL, 0, &fa_tid); if (!t) { fa_tid = 0; return NULL; } CloseHandle(t); if (WaitForSingleObject(fa_done, 5000)) return NULL; }
    q.parent = w; q.c = NULL; q.w = GetSystemMetrics(SM_CXSCREEN); q.h = GetSystemMetrics(SM_CYSCREEN); if (z.right > q.w) q.w = z.right; if (z.bottom > q.h) q.h = z.bottom; q.y = z.bottom - q.h;
    if (!PostThreadMessageA(fa_tid, WM_USER + 1, 0, (LPARAM)&q) || WaitForSingleObject(fa_done, 5000)) return NULL;
    return q.c;
}
/* the window that has the area is about to be destroyed (on its own thread) */
static HWND fa_seen[32]; static int fa_nseen;               /* windows that had a sizing frame: in full screen they have none */
static int fa_known(HWND w, LONG framed) { int i; for (i = 0; i < 32; i++) if (fa_seen[i] == w) return 1; if (framed) fa_seen[fa_nseen++ & 31] = w; return framed != 0; }
static LRESULT CALLBACK fa_cbt(int n, WPARAM a, LPARAM b) { if (n == HCBT_DESTROYWND && fa_area && fa_known((HWND)a, 0)) { int i; for (i = 0; i < 32; i++) if (fa_seen[i] == (HWND)a) fa_seen[i] = NULL; SendMessageA(fa_area, FA_DYING, a, 0); } return CallNextHookEx(NULL, n, a, b); }
static void fa_watch(HWND w) { static DWORD t[8]; DWORD k = GetWindowThreadProcessId(w, NULL); int i; for (i = 0; i < 8 && t[i]; i++) if (t[i] == k) return; if (i < 8 && SetWindowsHookExA(WH_CBT, fa_cbt, NULL, k)) t[i] = k; }
static void fa_to(HWND w) { static HWND lw; static DWORD lt; RECT q, a; if (!w) { PostMessageA(fa_area, FA_TO, 0, 0); return; } if (lw == w && GetTickCount() - lt < 500) return; lw = w; lt = GetTickCount(); if (GetClientRect(w, &q) && GetClientRect(fa_area, &a)) { fa_watch(w); PostMessageA(fa_area, FA_TO, (WPARAM)(q.bottom - a.bottom), (LPARAM)w); } }
static int fa_is(HWND w) { char c[12]; return w && GetClassNameA(w, c, 12) && !lstrcmpA(c, FA_C); }
/* the program's window for a DC that is current */
static HWND fa_win(void);
static HWND dcwin(HDC dc) { HWND w = WindowFromDC(dc); if (fa_tid && fa_is(w)) w = fa_win(); return w; }
static void realsize(int *w, int *h) { typedef HDC (WINAPI *T_DC)(void); RECT q = { 0, 0, 0, 0 }; HWND v = WindowFromDC(REAL(T_DC, OGL_wglGetCurrentDC)()); if (v) GetClientRect(v, &q); *w = q.right; *h = q.bottom; }
static void winsize(int *w, int *h) { typedef HDC (WINAPI *T_DC)(void); RECT q = { 0, 0, 0, 0 }; HWND v = x_lw ? x_lw : dcwin(REAL(T_DC, OGL_wglGetCurrentDC)()); if (v) GetClientRect(v, &q); *w = q.right ? q.right : x_vp[2]; *h = q.bottom ? q.bottom : x_vp[3]; }
static void aside(int w, int h)                             /* keep the window's lower left part */
{ KIND(C_COPY);
    typedef void (WINAPI *TG)(int, unsigned *); int W, H; realsize(&W, &H); if (w > W) w = W; if (h > H) h = H;
    once(); if (!x_sv.tex) REAL(TG, OGL_glGenTextures)(1, &x_sv.tex); rbind(0, x_sv.tex); unit(0);
    if (wpot(w) > x_sv.pw || wpot(h) > x_sv.ph) { if (wpot(w) > x_sv.pw) x_sv.pw = wpot(w); if (wpot(h) > x_sv.ph) x_sv.ph = wpot(h); REAL(X_TI, OGL_glTexImage2D)(0x0DE1, 0, 0x8058, x_sv.pw, x_sv.ph, 0, 0x1908, 0x1401, NULL); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2801, 0x2600); REAL(T_TPI, OGL_glTexParameteri)(0x0DE1, 0x2800, 0x2600); }
    { DWORD t0 = GetTickCount(); if (fbway() == 1) readcopy(0, 0, 0, 0, w, h); else cardcopy(0, 0, 0, 0, w, h); slow("put aside", t0, w, h); } x_sv.w = w; x_sv.h = h;
}
/* When another process owns the window and changes its size, ATI's Windows 98 driver answers the next swap with "failed" (ANGLE, which swaps
 * through GDI and not through this layer, then gives the context up), and it keeps the old height for the viewport, even if the same viewport
 * is set again. Letting the context go and taking it back cures both (tools/rszt.c). Before a new picture, and once more before ANGLE's swap. */
static void masks_go(void) { typedef void (WINAPI *TD)(int, const unsigned *); int i; for (i = 0; i < 32; i++) if (x_mk[i].tex) { REAL(TD, OGL_glDeleteTextures)(1, &x_mk[i].tex); ZeroMemory(&x_mk[i], sizeof x_mk[0]); } for (i = 0; i < 4; i++) x_real[i] = 0xFFFFFFFF; }
static int cur_win(HWND w, HDC dc);
/* The driver takes new memory for the area when it comes into another window. If the card is full at that moment, it draws with the processor from then on (a clear: 450 ms
 * instead of 1, every draw about 100). The masks go, they are quickly made again, and the area is put in once more. */
static int x_seat;
static void seat_again(HWND c)
{
    static DWORD last; static int tries; DWORD now = GetTickCount(); HWND p = GetParent(c); x_seat = 0; if (now - last > 20000) tries = 0; if (++tries > 4 || !p || p == fa_home) return; last = now;
    masks_go(); fa_to(NULL); InvalidateRect(p, NULL, FALSE); lprintf("gl32: drawn by the processor: the area is taken out of window %08lx and put in again (%d)\r\n", (DWORD)(ULONG_PTR)p, tries);
}
static void sized(void)
{
    typedef HDC (WINAPI *T_DC)(void); typedef HGLRC (WINAPI *T_RC)(void); typedef BOOL (WINAPI *T_MC)(HDC, HGLRC); static struct { HWND w; LONG x, y; } W[32]; static LONG nl; int i, f = -1; HDC dc = REAL(T_DC, OGL_wglGetCurrentDC)(); RECT q; HWND w = WindowFromDC(dc);
    if (!x_lw && w && fa_tid && fa_is(w)) { if ((x_seat || x_slowd >= 4) && w == fa_area) seat_again(w); x_slowd = 0; POINT o = { 0, 0 }; RECT a; HWND p = fa_win(); if (p && GetParent(w) == p && GetClientRect(p, &q) && GetClientRect(w, &a) && ClientToScreen(p, &o)) { POINT c = { 0, 0 }; ClientToScreen(w, &c); if (c.y - o.y != q.bottom - a.bottom) { SetWindowPos(w, NULL, 0, q.bottom - a.bottom, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS); dmg_all(); if (InterlockedIncrement(&nl) <= 60) lprintf("gl32: window %08lx now %ldx%ld, the area moved to %ld\r\n", (DWORD)(ULONG_PTR)p, q.right, q.bottom, q.bottom - a.bottom); if (x_windrawn) InvalidateRect(p, NULL, FALSE); } } return; }
    if (x_lw || !w || !cur_win(w, dc) || !GetClientRect(w, &q)) return;      /* a window that is gone: Windows has given its DC to another one (seen: the taskbar's), and taking the context back fails */
    /* never without need: with the card full, a window that is taken again has its picture outside the card from then on, every copy out of it 100 ms */
    for (i = 0; i < 32 && W[i].w != w; i++) if (f < 0 && (!W[i].w || !IsWindow(W[i].w))) f = i;
    if (i == 32 || W[i].x != q.right || W[i].y != q.bottom) { HGLRC rc = REAL(T_RC, OGL_wglGetCurrentContext)(); T_MC m = REAL(T_MC, OGL_wglMakeCurrent); BOOL k; m(NULL, NULL); k = m(dc, rc);
        if (InterlockedIncrement(&nl) <= 60) lprintf("gl32: window %08lx now %ldx%ld, context taken again: %d%s\r\n", (DWORD)(ULONG_PTR)w, q.right, q.bottom, k, x_windrawn ? " (in the middle of a picture)" : "");
        if (x_windrawn) InvalidateRect(w, NULL, FALSE); }  /* this picture was drawn with the old height: ask the program for another */
    if (i == 32) { i = f < 0 ? 31 : f; W[i].w = w; }
    W[i].x = q.right; W[i].y = q.bottom;
}
/* the last steps, written into the log when the program ends hard */
static struct { char c; DWORD t, a, b, d; } x_ev[64]; static int x_evn;
static void step(char c, DWORD a, DWORD b) { typedef HDC (WINAPI *T_DC)(void); int i = x_evn++ & 63; x_ev[i].c = c; x_ev[i].t = GetTickCount(); x_ev[i].a = a; x_ev[i].b = b; x_ev[i].d = (DWORD)(ULONG_PTR)REAL(T_DC, OGL_wglGetCurrentDC)(); }
static void ev_out(void) { int i, k = x_evn > 64 ? x_evn - 64 : 0; for (; k < x_evn; k++) { i = k & 63; lprintf("step %lu %c %08lx %08lx dc on %08lx\r\n", x_ev[i].t, x_ev[i].c, x_ev[i].a, x_ev[i].b, x_ev[i].d); } }
static void stat_draw(void);
static void fa_follow(void);
static void fb_begin(int clear)
{ KIND(C_FB);
    unsigned t; int lost = 0; if (x_stat) stat_draw();
    if (!x_cur_fb) {
        if (!x_windrawn) { fa_follow(); sized(); }
        x_windrawn = 1; return;
    }
    if (x_fbdrawn || flipped()) return;
    if (x_nofx) { x_fbdrawn = 2; return; }
    t = x_fb[x_cur_fb].tex; if (!t || t >= GX_TEX || !x_tx[t].w) { x_fbdrawn = 1; return; }
    {   /* as it is, if it fits the back buffer; a large one straight into the window, if it is the only one and goes there one to one. Else (a second large one, one
         * larger than the window: a page that fades, is scaled, glows) at half its size or less: there is no room on the card for two or three of 8 MB. Before
         * 2026-12-29 such a one was left out. */
        int W, H, RW, RH, i, k, w = x_tx[t].w, h = x_tx[t].h, over; realsize(&RW, &RH); over = w > RW + 64 || h > RH + 64; k = 0;
        if (BIG(w, h)) {
            winsize(&W, &H); i = learnt(w, h, W, H, 1);
            if (x_lrn[i].known && !x_dir && !x_windrawn) { x_dir = x_cur_fb; x_dX = x_lrn[i].dX; x_dY = x_lrn[i].dY; for (k = 0; k < 4; k++) x_R[k] = x_lrn[i].R[k]; x_comp = 0; vs(); return; }
            if (over || x_dir || x_windrawn || x_lrn[i].tries++ > 6) k = 1;
        } else if (over) k = 1;
        if (k) while (k < 4 && ((w >> k) > RW || (h >> k) > RH || (w >> k) * (h >> k) > 300000)) k++;
        if (small(t, k)) { static LONG n; if (k && InterlockedIncrement(&n) <= 20) lprintf("gl32: framebuffer %u (%dx%d) is drawn at 1/%d of its size\r\n", x_cur_fb, w, h, 1 << k); if (!clear) lost = 1; }
    }
    if (x_tx[t].fresh) { static LONG n; if (!clear) { lost = 1; if (InterlockedIncrement(&n) <= 20) lprintf("gl32: framebuffer %u (%dx%d) begun without a clear, new: emptied\r\n", x_cur_fb, x_tx[t].w, x_tx[t].h); } x_tx[t].fresh = 0; }
    x_fbh[0] = 0x811C9DC5; x_fbh[1] = clear ? 1 : x_ts[t];     /* not cleared: what was in it counts too */
    x_fbdrawn = 1; if (x_windrawn || x_dir) aside(SW(t), SH(t));
    if (!clear && !lost) quad(t, 0, 0, (float)x_tx[t].w / PW(t), (float)x_tx[t].h / PH(t), 0, 0, SW(t), SH(t), SW(t), SH(t));
    vs();
    if (lost) { REAL(void (WINAPI *)(float, float, float, float), OGL_glClearColor)(0, 0, 0, 0); REAL(T_E, OGL_glDisable)(0x0C11); REAL(T_E, OGL_glEnable)(0x0C11); REAL(T_4I, OGL_glScissor)(0, 0, SW(t), SH(t)); REAL(T_E, OGL_glClear)(0x4000);
        REAL(void (WINAPI *)(float, float, float, float), OGL_glClearColor)(x_st.cc[0], x_st.cc[1], x_st.cc[2], x_st.cc[3]); vs(); }
}
static int fbsame(void) { static int m = -1; if (m < 0) { char b[4]; m = !(GetEnvironmentVariableA("GFXEX_SAME", b, 4) == 1 && b[0] == '0'); } return m; }      /* GFXEX_SAME=0: unchanged ones are handed over too */
static void back_aside(void) { quad(x_sv.tex, 0, 0, (float)x_sv.w / x_sv.pw, (float)x_sv.h / x_sv.ph, 0, 0, x_sv.w, x_sv.h, x_sv.w, x_sv.h); x_sv.w = 0; }
static void fb_end(void)
{ KIND(C_FB);
    unsigned t = x_fb[x_cur_fb].tex; int d = x_fbdrawn; x_fbdrawn = 0; if (!x_cur_fb || d != 1 || !t || t >= GX_TEX || !x_tx[t].w) { if (d == 1 && x_sv.w) back_aside(); return; }
    {   static struct { DWORD a, b, ser; } L[GX_TEX];            /* drawn with the same steps as the last time: the same picture, and the texture still has it */
        int big = SW(t) * SH(t) > 65536, same = L[t].a == x_fbh[0] && L[t].b == x_fbh[1] && L[t].ser == x_ts[t] && x_ts[t];
        if (!same || fbsame() == 0) { LARGE_INTEGER q0, q1, qf; DWORD t0 = GetTickCount(); QueryPerformanceCounter(&q0); rbind(0, t); unit(0); keepcopy(t, 0, 0, 0, 0, SW(t), SH(t)); slow("copy into the texture", t0, x_tx[t].w, x_tx[t].h);
            if (big) { QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&qf); x_cpn[0]++; if (qf.QuadPart) x_cpn[1] += (DWORD)((q1.QuadPart - q0.QuadPart) * 1000000 / qf.QuadPart); } } else if (big) x_cpn[2]++;
        cpstat(); if (!same) { x_ts[t] = ++x_tsn; L[t].a = x_fbh[0]; L[t].b = x_fbh[1]; L[t].ser = x_ts[t]; } }
    x_tx[t].vf = 0; if (x_sv.w) back_aside();
}
static void WINAPI y_glBindFramebuffer(GLenum t, unsigned f) { if (f >= GX_FB) { XW("gl32: framebuffer %u\r\n", f); return; } if (t != 0x8CA9) x_rd_fb = f; if (t != 0x8CA8 && f != x_cur_fb) { fb_end(); x_cur_fb = f; vs(); } }
static void WINAPI y_glBlitFramebuffer(int sx0, int sy0, int sx1, int sy1, int dx0, int dy0, int dx1, int dy1, unsigned m, GLenum fl)
{
    unsigned s = x_fb[x_rd_fb].tex, d = x_fb[x_cur_fb].tex; int W, H; float q = 1; (void)fl; if (!(m & 0x4000) || x_rd_fb == x_cur_fb) return;
    if (x_dir && x_rd_fb == x_dir) {                        /* what is behind an effect: kept upside down (vf) */
        int h, w = sx1 - sx0, g = sy1 - sy0; if (!x_cur_fb || !d || d >= GX_TEX || !x_tx[d].w || x_fbdrawn || w != dx1 - dx0 || g != dy1 - dy0 || w <= 0 || g <= 0) { XW("gl32: this copy of the picture is not possible\r\n"); return; }
        small(d, 0); h = x_tx[d].h; rbind(0, d); unit(0); keepcopy(d, dx0, h - dy1, sx0 + x_dX, x_dY - sy1, w, g); x_tx[d].vf = 1; x_ts[d] = ++x_tsn; return; }
    if (!x_rd_fb) {                                         /* from the window's picture, which is in the back buffer */
        if (!x_cur_fb || !d || d >= GX_TEX || !x_tx[d].w || x_fbdrawn || sx1 - sx0 != dx1 - dx0 || sy1 - sy0 != dy1 - dy0 || sx1 < sx0 || dy1 < dy0) { XW("gl32: this copy from the window is not possible\r\n"); return; }
        small(d, 0); rbind(0, d); unit(0); keepcopy(d, dx0, dy0, sx0, sy0, sx1 - sx0, sy1 - sy0); x_ts[d] = ++x_tsn; return; }
    if (!s || s >= GX_TEX || !x_tx[s].w) return;
    fb_begin(0); if (x_cur_fb) { if (!d || d >= GX_TEX) return; W = SW(d); H = SH(d); q = 1.0f / (1 << x_tx[d].sh); } else winsize(&W, &H);
    if (x_cur_fb && x_fbdrawn == 1) { DWORD k[11] = { s, x_ts[s], sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, x_tx[s].vf }; DWORD z = dmg_state(hmix(0x5EEDB117, k, sizeof k)); x_fbh[0] = hmix(x_fbh[0], &z, 4); }
    quad(s, (float)sx0 / PW(s), (float)sy0 / PH(s), (float)sx1 / PW(s), (float)sy1 / PH(s), dx0 * q, dy0 * q, dx1 * q, dy1 * q, W, H);
}
static int copyout(unsigned t, int x, int y, int sx, int sy, int w, int h) { if (!x_dir || x_rd_fb != x_dir) return 0; keepcopy(t, x, x_tx[t].h - y - h, sx + x_dX, x_dY - sy - h, w, h); x_tx[t].vf = 1; return 1; }
static void WINAPI y_glGenFramebuffers(int n, unsigned *o) { int i, k; for (i = 0; i < n; i++) { for (k = 1; k < GX_FB - 1 && x_fb[k].used; k++) ; x_fb[k].used = 1; x_fb[k].tex = x_fb[k].rb = 0; o[i] = k; } }
static void WINAPI y_glDeleteFramebuffers(int n, const unsigned *o) { int i; for (i = 0; i < n; i++) if (o[i] && o[i] < GX_FB) { if (x_cur_fb == o[i]) { fb_end(); x_cur_fb = 0; } x_fb[o[i]].used = 0; } }
static void WINAPI y_glFramebufferTexture2D(GLenum t, GLenum a, GLenum tt, unsigned x, int l) { (void)t; (void)tt; (void)l; if (a == 0x8CE0 && x_cur_fb) { if (x_fb[x_cur_fb].tex != x) fb_end(); x_fb[x_cur_fb].tex = x; } }
static void WINAPI y_glFramebufferRenderbuffer(GLenum t, GLenum a, GLenum rt, unsigned r) { (void)t; (void)rt; if (a == 0x8CE0 && x_cur_fb) x_fb[x_cur_fb].rb = r; }
static GLenum WINAPI y_glCheckFramebufferStatus(GLenum t) { (void)t; return 0x8CD5; }
static void WINAPI y_glGenNames(int n, unsigned *o) { static unsigned k = 1; while (n--) *o++ = k++; }
static void WINAPI y_glVoid2(unsigned a, unsigned b) { (void)a; (void)b; }
static void WINAPI y_glVoid0(void) { }
static void WINAPI y_glVoid1(unsigned a) { (void)a; } static void WINAPI y_glVoid3(unsigned a, unsigned b, unsigned c) { (void)a; (void)b; (void)c; } static void WINAPI y_glVoid4(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; } static void WINAPI y_glVoid5(unsigned a, unsigned b, unsigned c, unsigned d, unsigned e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
static void WINAPI y_glViewport(int x, int y, int w, int h) { x_vp[0] = x; x_vp[1] = y; x_vp[2] = w; x_vp[3] = h; vs(); }
static void WINAPI y_glClear(GLenum m) { KIND(C_EMIT); once(); if (!x_cur_fb && x_dir && !x_comp) {                         /* only round the picture that is there already */
        int W, H, k; x_windrawn = 1; if (x_st.sc) return; winsize(&W, &H); REAL(T_E, OGL_glEnable)(0x0C11);
        for (k = 0; k < 4; k++) { int a = k == 1 ? x_R[2] : 0, b = k == 3 ? x_R[3] : k == 2 ? 0 : x_R[1], c = k == 0 ? x_R[0] : W, d = k == 2 ? x_R[1] : k == 3 ? H : x_R[3]; if (c > a && d > b) { REAL(T_4I, OGL_glScissor)(a, b, c - a, d - b); REAL(T_E, OGL_glClear)(m & 0x4500); } }
        dmg_all(); vs(); return; }
    fb_begin(!x_st.sc && (m & 0x4000) && x_st.cm[0] && x_st.cm[1] && x_st.cm[2] && x_st.cm[3]); if (x_fbdrawn == 2) return;   /* only a clear of all colours makes the old picture needless: Chromium also begins with one of the stencil alone */ if (!x_cur_fb) dmg_clear(m); else if (x_fbdrawn == 1) { DWORD k = dmg_state(hmix(m, x_st.cc, sizeof x_st.cc)); x_fbh[0] = hmix(x_fbh[0], &k, 4); } { DWORD t0 = GetTickCount(); REAL(T_E, OGL_glClear)(m & 0x4500); if (!x_cur_fb && GetTickCount() - t0 > 150) x_seat++; slow("clear", t0, m, 0); } }
static void WINAPI y_glEnable(GLenum c) { if (c == 0x0BE2) x_st.bl = 1; else if (c == 0x0C11) { x_st.sc = 1; if (x_cur_fb) { vs(); return; } } if (c == 0x0BE2 || c == 0x0C11 || c == 0x0B90 || c == 0x0B71 || c == 0x0B44 || c == 0x0BD0) REAL(T_E, OGL_glEnable)(c); }
static void WINAPI y_glDisable(GLenum c) { if (c == 0x0BE2) x_st.bl = 0; else if (c == 0x0C11) { x_st.sc = 0; if (x_cur_fb) { vs(); return; } } if (c == 0x0BE2 || c == 0x0C11 || c == 0x0B90 || c == 0x0B71 || c == 0x0B44 || c == 0x0BD0) REAL(T_E, OGL_glDisable)(c); }
static void WINAPI y_glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { typedef void (WINAPI *T)(GLenum, GLenum); procs(); x_st.f[0] = a; x_st.f[1] = b; x_st.f[2] = c; x_st.f[3] = d; if (r_bfs && (a != c || b != d)) r_bfs(a, b, c, d); else REAL(T, OGL_glBlendFunc)(a, b); }
static void WINAPI y_glBlendFunc(GLenum a, GLenum b) { y_glBlendFuncSeparate(a, b, a, b); }
static void WINAPI y_glScissor(int x, int y, int w, int h) { x_st.box[0] = x; x_st.box[1] = y; x_st.box[2] = w; x_st.box[3] = h; vs(); }
static void WINAPI y_glClearColor(float a, float b, float c, float d) { x_st.cc[0] = a; x_st.cc[1] = b; x_st.cc[2] = c; x_st.cc[3] = d; REAL(void (WINAPI *)(float, float, float, float), OGL_glClearColor)(a, b, c, d); }
static void WINAPI y_glColorMask(BYTE a, BYTE b, BYTE c, BYTE d) { x_st.cm[0] = a; x_st.cm[1] = b; x_st.cm[2] = c; x_st.cm[3] = d; REAL(void (WINAPI *)(BYTE, BYTE, BYTE, BYTE), OGL_glColorMask)(a, b, c, d); }
/* ---- one context of the driver for each window
 * ATI's Windows 98 driver shows nothing any more in a window whose context has drawn in another window meanwhile (a menu, a bubble). The
 * program has one context; here each window gets one of its own that shares the textures, and is told the state when it comes on. */
static struct { HWND w; HGLRC of, rc; unsigned fs[2]; HDC dc; int drawn; HWND c; HDC cdc; } x_rc[24]; static int x_ar = -1;      /* x_ar: the one with the area */ static HWND x_want;      /* this window should get it */
static HWND fa_win(void) { return x_ar >= 0 ? x_rc[x_ar].w : NULL; } static int x_rcn = -1; static HGLRC x_prog_rc;
static void restate(void)
{
    int k; for (k = 0; k < 4; k++) { x_on[k] = -1; x_real[k] = 0; } x_unow = -1; x_env = 0; x_fson = -1; x_init_done = 0; once();
    REAL(T_E, OGL_glDisable)(0x8920); x_fson = 0; if (x_st.bl) REAL(T_E, OGL_glEnable)(0x0BE2); else REAL(T_E, OGL_glDisable)(0x0BE2); 
    y_glBlendFuncSeparate(x_st.f[0], x_st.f[1], x_st.f[2], x_st.f[3]); y_glClearColor(x_st.cc[0], x_st.cc[1], x_st.cc[2], x_st.cc[3]); y_glColorMask(x_st.cm[0], x_st.cm[1], x_st.cm[2], x_st.cm[3]);
    vs();
    { X_PS ps = REAL(X_PS, OGL_glPixelStorei); ps(0x0CF5, x_upack[0]); ps(0x0CF2, x_upack[1]); ps(0x0CF3, x_upack[2]); ps(0x0CF4, x_upack[3]); }
}
/* GFXEX_STAT=1: every 2 s for each window: pictures, draw calls, switches to it, ms from its first call to its last, and between pictures */
static struct { HWND w; int pic, drw, mc; double ms, gapmax; LARGE_INTEGER t0, last; int open; } x_ws[8]; static DWORD x_stt;
static int stat_i(void) { typedef HDC (WINAPI *T_DC)(void); HWND w; int i; if (x_stat < 0) { char b[4]; x_stat = GetEnvironmentVariableA("GFXEX_STAT", b, 4) == 1 && b[0] == '1'; } if (!x_stat) return -1; w = WindowFromDC(REAL(T_DC, OGL_wglGetCurrentDC)()); for (i = 0; i < 8; i++) if (x_ws[i].w == w) return i; for (i = 0; i < 8; i++) if (!x_ws[i].w || !IsWindow(x_ws[i].w)) { ZeroMemory(&x_ws[i], sizeof x_ws[0]); x_ws[i].w = w; return i; } return -1; }
static void stat_draw(void) { int i = stat_i(); if (i < 0) return; x_ws[i].drw++; if (!x_ws[i].open) { x_ws[i].open = 1; QueryPerformanceCounter(&x_ws[i].t0); } }
static void stat_pic(void)
{
    LARGE_INTEGER n, fq; int i = stat_i(), k; DWORD d; double g; if (i < 0) return; QueryPerformanceCounter(&n); QueryPerformanceFrequency(&fq);
    if (x_ws[i].open) { x_ws[i].pic++; x_ws[i].ms += (n.QuadPart - x_ws[i].t0.QuadPart) * 1000.0 / fq.QuadPart; x_ws[i].open = 0; if (x_ws[i].last.QuadPart && (g = (n.QuadPart - x_ws[i].last.QuadPart) * 1000.0 / fq.QuadPart) > x_ws[i].gapmax) x_ws[i].gapmax = g; x_ws[i].last = n; }
    d = GetTickCount() - x_stt; if (d < 2000) return; x_stt = GetTickCount();
    for (k = 0; k < 8; k++) if (x_ws[k].w && (x_ws[k].pic || x_ws[k].mc)) { lprintf("stat %lu ms: window %08lx pictures %d draws %d switches %d, %d us each, longest gap %d ms, kept results used %d of %d, wrong %d\r\n", d, (DWORD)(ULONG_PTR)x_ws[k].w, x_ws[k].pic, x_ws[k].drw, x_ws[k].mc, x_ws[k].pic ? (int)(x_ws[k].ms * 1000 / x_ws[k].pic) : 0, (int)x_ws[k].gapmax, x_mhit, x_mhit + x_mmiss, x_mbad); x_mhit = x_mmiss = 0; { static const char *const K[C_N] = { "outside", "shaders", "masks", "gradients", "figures", "driver", "copies", "uploads", "show", "framebuffers" }; char b[300]; int q, z = 0; cat(x_cat); for (q = 1; q < C_N; q++) { z += wsprintfA(b + z, " %s %d", K[q], (int)(x_ct[q] / 1600 / (x_ws[k].pic ? x_ws[k].pic : 1))); x_ct[q] = 0; } lprintf("kinds, us a picture:%s\r\n", b); } x_ws[k].pic = x_ws[k].drw = x_ws[k].mc = 0; x_ws[k].ms = x_ws[k].gapmax = 0; }
}
/* GFXEX_STAT=1: what the textures of the program and this layer's own take on the card */
static void stat_mem(void)
{
    int i, n = 0, m = 0, k, top; DWORD a = 0, b = 0, z; static BYTE seen[GX_TEX]; char l[400]; static LONG tm; if (GetTickCount() - (DWORD)tm < 2000) return; tm = (LONG)GetTickCount();
    for (i = 1; i < GX_TEX; i++) if (x_tx[i].w) { n++; a += x_tx[i].pw * x_tx[i].ph * (x_tx[i].kind == 2 || x_tx[i].kind == 4 ? 1 : 4); }
    for (i = 0; i < 32; i++) if (x_mk[i].tex) { m++; b += x_mk[i].pw * x_mk[i].ph; }
    lprintf("mem: %d textures %lu KB, %d masks %lu Kpixels, put aside %dx%d; largest:", n, a >> 10, m, b >> 10, x_sv.pw, x_sv.ph); ZeroMemory(seen, sizeof seen);
    for (l[0] = 0, k = 0; k < 14; k++) { for (top = 0, z = 0, i = 1; i < GX_TEX; i++) if (x_tx[i].w && !seen[i] && (DWORD)x_tx[i].pw * x_tx[i].ph > z) { z = x_tx[i].pw * x_tx[i].ph; top = i; } if (!top) break; seen[top] = 1; wsprintfA(l + lstrlenA(l), " %d:%dx%d(%dx%d)%s", top, x_tx[top].pw, x_tx[top].ph, x_tx[top].w, x_tx[top].h, x_tx[top].kind == 2 || x_tx[top].kind == 4 ? "a" : ""); }
    lputs(l); lputs("\r\n");
}
/* Soft windows. ATI's Windows 98 driver cannot live with the menus and bubbles of a browser: it has room for ten windows in a process and forgets one only when
 * a thread it watches destroys it; from the tenth on it draws with the processor, 50 times slower and wrong, and in the end faults (tools/glmanyw.c). If the
 * thread that makes the windows is watched, the two threads wait for each other in the driver sooner or later. So the driver never gets to know them:
 * they are drawn in the lower left corner of ANGLE's hidden window and put on the screen with GDI (8 ms for 342x363; they seldom change). That needs a host that
 * calls the layer around the program's SwapBuffers, which goes to GDI and past the layer (KernelEx-NG after build 221); without one it is as before. */
static int x_host;
/* KernelEx-NG build 224 and later says from the start that it calls GfxExShowing and GfxExShow; the build before is noticed at the first picture */
static int hosted(void) { static int k = -1; char b[4]; if (k < 0) k = GetEnvironmentVariableA("KEXNG_GLSHOW", b, 4) == 1 && b[0] == '1'; return x_host || k; }
static int soft(HWND w, HGLRC rc)
{
    LONG s; RECT q, z; int i; if (!hosted() || !win9x()) return -1;
    s = GetWindowLongA(w, GWL_STYLE); if (!(s & WS_POPUP) || (s & WS_THICKFRAME) || !GetClientRect(w, &q)) return -1;
    for (i = 0; i < 24; i++) if (x_rc[i].w && x_rc[i].w == w) return -1;      /* has its own already */
    for (i = 0; i < 24; i++) if (x_rc[i].w && x_rc[i].of == rc && x_rc[i].rc == rc && x_rc[i].dc) break;
    if (i == 24 || IsWindowVisible(x_rc[i].w) || !GetClientRect(x_rc[i].w, &z) || q.right > z.right || q.bottom > z.bottom) { static LONG n; if (InterlockedIncrement(&n) <= 10) lprintf("gl32: window %08lx (%ldx%ld) gets buffers of its own\r\n", (DWORD)(ULONG_PTR)w, q.right, q.bottom); return -1; }
    { static LONG n; if (x_lw != w && InterlockedIncrement(&n) <= 10) lprintf("gl32: window %08lx (%ldx%ld) is drawn in the hidden window %08lx\r\n", (DWORD)(ULONG_PTR)w, q.right, q.bottom, (DWORD)(ULONG_PTR)x_rc[i].w); }
    return i;
}
/* The host calls GfxExShowing before every SwapBuffers of the program, on that thread, then GfxExShow; if that says TRUE the picture is on the screen already
 * and SwapBuffers must not be called. */
void WINAPI GfxExShowing(HDC dc)
{
    if (g_gl32 <= 0) return; x_host = 1; step('s', (DWORD)(ULONG_PTR)WindowFromDC(dc), (DWORD)(ULONG_PTR)dc);
    if (x_rcn >= 0 && x_fbdrawn == 1) fb_end();
}
/* While a page loads, the browser draws its little loading animations as often as it can: 25 to 35 pictures a second, and with all that belongs to one (this layer, the browser's own
 * threads) they took 60 to 75 % of a 1.6 GHz processor; the page itself got 12 to 19 % (2026-12-31). So pictures without a film come x_pace ms apart at least, unless somebody is using the
 * mouse or the keyboard. Waiting here holds the browser's drawing back; nothing is left out. GFXEX_PACE=ms (0: off). */
static DWORD x_usedt; static int x_pace = -1;
static void pace(void)
{
    static DWORD last; static POINT c0; POINT c; DWORD t = GetTickCount(); int k;
    if (x_pace < 0) { char b[8]; x_pace = 70; if (GetEnvironmentVariableA("GFXEX_PACE", b, 8) - 1 < 6) for (x_pace = 0, k = 0; b[k] >= '0' && b[k] <= '9'; k++) x_pace = x_pace * 10 + b[k] - '0'; if (x_pace > 500) x_pace = 500; }
    if (GetCursorPos(&c) && (c.x != c0.x || c.y != c0.y)) { c0 = c; x_usedt = t; }
    for (k = 1; k < 255 && t - x_usedt > 300; k++) if (GetAsyncKeyState(k) & 0x8000) x_usedt = t;
    if (x_pace && t - x_filmt > 400 && t - x_usedt > 1500 && t - last < (DWORD)x_pace) Sleep(x_pace - (t - last));
    last = GetTickCount();
}
static int has_area(void) { return x_rcn >= 0 && x_rc[x_rcn].w && x_rc[x_rcn].c; }
/* this part of the back buffer onto the screen through GDI */
static int bygdi(HDC dc, const int *c)
{
    static BYTE *m; static int mn; static LONG n; BITMAPINFO b; int k, W, H, x = c[0], y = c[1], w = c[2] - x, h = c[3] - y; DWORD t0 = GetTickCount(); if (w <= 0 || h <= 0) return 1;
    if (w * h * 4 > mn) { if (m) VirtualFree(m, 0, MEM_RELEASE); mn = w * h * 4; m = VirtualAlloc(NULL, mn, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); if (!m) { mn = 0; return 0; } }
    winsize(&W, &H); for (k = w * h < 16384 ? 2 : 1; k > 0; k--) { REAL(X_TI2, OGL_glReadPixels)(x, y, w, h, 0x80E1, 0x1401, m); if (k > 1) REAL(void (WINAPI *)(void), OGL_glFinish)(); }      /* a small one may be the result of the read before */
    ZeroMemory(&b, sizeof b); b.bmiHeader.biSize = sizeof b.bmiHeader; b.bmiHeader.biWidth = w; b.bmiHeader.biHeight = h; b.bmiHeader.biPlanes = 1; b.bmiHeader.biBitCount = 32;
    SetDIBitsToDevice(dc, x, H - y - h, w, h, 0, 0, 0, h, m, &b, DIB_RGB_COLORS); GdiFlush(); if (InterlockedIncrement(&n) <= 12) lprintf("gl32: covered window: %d,%d %dx%d through GDI, %lu ms\r\n", x, y, w, h, GetTickCount() - t0); return 1;
}
BOOL WINAPI GfxExShow(HDC dc)
{ KIND(C_SHOW); tr5(0x10006, 0, 0, 0, 0); pace();
    if (g_gl32 > 0 && !x_lw && x_rcn >= 0 && x_rc[x_rcn].c && WindowFromDC(dc) == x_rc[x_rcn].w) { typedef BOOL (WINAPI *T_SW)(HDC); if (x_dgi >= 0 && x_dg[x_dgi].cpu && bygdi(x_rc[x_rcn].cdc, x_dg[x_dgi].c)) { x_dg[x_dgi].cpu = 0; return TRUE; } REAL(T_SW, OGL_wglSwapBuffers)(x_rc[x_rcn].cdc); return TRUE; }
    static BYTE *m; static int mn; BITMAPINFO b; int W, H, k; RECT q; if (g_gl32 <= 0 || !x_lw || dc != x_ldc) return FALSE;
    if (!GetClientRect(x_lw, &q) || q.right <= 0 || q.bottom <= 0) return TRUE;
    W = q.right; H = q.bottom; if (W * H * 4 > mn) { if (m) VirtualFree(m, 0, MEM_RELEASE); mn = W * H * 4; m = VirtualAlloc(NULL, mn, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); if (!m) { mn = 0; return TRUE; } }
    for (k = W * H < 16384 ? 2 : 1; k > 0; k--) { REAL(X_TI2, OGL_glReadPixels)(0, 0, W, H, 0x80E1, 0x1401, m); if (k > 1) REAL(void (WINAPI *)(void), OGL_glFinish)(); }      /* a small one may be the result of the read before */
    ZeroMemory(&b, sizeof b); b.bmiHeader.biSize = sizeof b.bmiHeader; b.bmiHeader.biWidth = W; b.bmiHeader.biHeight = H; b.bmiHeader.biPlanes = 1; b.bmiHeader.biBitCount = 32;
    SetDIBitsToDevice(dc, 0, 0, W, H, 0, 0, 0, H, m, &b, DIB_RGB_COLORS); GdiFlush(); if (x_want == x_lw) { fa_to(x_lw); x_want = NULL; } return TRUE;
}
/* the windows with a frame to size them by; GFXEX_AREA=0: never (tests) */
/* a new picture begins, and the area may have come or gone since the last one: ANGLE does not say again which window it draws */
static HDC x_adc;                                           /* the program's DC of the window that is on */
static int fa_front(HWND w, HWND p) { return !p || p == fa_home || !IsWindowVisible(p) || IsIconic(p) || GetForegroundWindow() == w; }
static void fa_mine(HWND w) { static LONG n; if (x_rc[x_ar].w == w) return; if (InterlockedIncrement(&n) <= 60) lprintf("gl32: the area is in window %08lx now (before: %08lx)\r\n", (DWORD)(ULONG_PTR)w, (DWORD)(ULONG_PTR)x_rc[x_ar].w); x_rc[x_ar].w = w; x_rc[x_ar].drawn = 0; x_dgi = -1; dmg_all(); }
static void fa_follow(void)
{
    HWND p, w; if (x_ar < 0 || x_rcn != x_ar || !x_rc[x_ar].c) return; p = GetParent(x_rc[x_ar].c);
    if (x_lw) { w = x_lw; if (p == w) { x_lw = NULL; x_want = NULL; fa_mine(w); vs(); } else if (fa_front(w, p)) x_want = w; }
    else if (p != (w = x_rc[x_ar].w) && x_adc && WindowFromDC(x_adc) == w) { x_lw = w; x_ldc = x_adc; if (fa_front(w, p)) x_want = w; }
}
static int fa_want(HWND w) { char b[20]; if (GetClassNameA(w, b, 17) && !memcmp(b, "ANGLE DisplayWGL", 16)) return 0; if (!win9x() && GetEnvironmentVariableA("GFXEX_AREA", b, 4) != 1) return 0; if (GetEnvironmentVariableA("GFXEX_AREA", b, 4) == 1 && b[0] == '0') return 0; return (hosted() || (GetEnvironmentVariableA("GFXEX_AREA", b, 4) == 1 && b[0] == '1')) && fa_known(w, GetWindowLongA(w, GWL_STYLE) & WS_THICKFRAME); }
/* what is drawn now is for a window that nobody sees (ANGLE's own), not for a menu that is only drawn there; GFXEX_KEEP=1: always (tests) */
static int offscreen(void) { static int f = -1; char b[4]; if (f < 0) f = GetEnvironmentVariableA("GFXEX_KEEP", b, 4) == 1 && b[0] == '1'; return f || (win9x() && !x_lw && x_rcn >= 0 && x_rc[x_rcn].w && !x_rc[x_rcn].c && !IsWindowVisible(x_rc[x_rcn].w)); }
static int cur_win(HWND w, HDC dc) { return x_rcn >= 0 && x_rc[x_rcn].w == w && x_rc[x_rcn].dc == dc; }
static BOOL WINAPI y_wglMakeCurrent(HDC dc, HGLRC rc)
{
    typedef BOOL (WINAPI *T)(HDC, HGLRC); typedef HGLRC (WINAPI *T_CC)(HDC); typedef BOOL (WINAPI *T_SH)(HGLRC, HGLRC); typedef BOOL (WINAPI *T_DEL)(HGLRC); T mc = REAL(T, OGL_wglMakeCurrent); HWND w = rc ? WindowFromDC(dc) : NULL; int i, f = -1; BOOL r;
    if (x_fbdrawn == 1) fb_end();                              /* a framebuffer half drawn belongs to the window it was begun in: copied out, that window's picture put back */
    if (x_rcn >= 0) { x_rc[x_rcn].fs[0] = x_fsv[0]; x_rc[x_rcn].fs[1] = x_fsv[1]; x_rc[x_rcn].drawn = x_windrawn; }
    i = -1; if (rc && w && x_ar >= 0 && x_rc[x_ar].of == rc && x_rc[x_ar].c && IsWindow(x_rc[x_ar].c) && fa_want(w)) {
        HWND p = GetParent(x_rc[x_ar].c); x_want = NULL; x_adc = dc; if (p != w) { i = x_ar; if (fa_front(w, p)) x_want = w; } else if (x_rc[x_ar].w != w) { fa_mine(w); x_windrawn = 0; } }
    if (rc && w && (i >= 0 || (i = soft(w, rc)) >= 0)) {                  /* no context and no buffers for this one */
        if (x_rcn != i || !x_prog_rc) { r = mc(x_rc[i].dc, x_rc[i].rc); if (!r) return r; }
        if (x_lw != w) x_windrawn = 0; x_lw = w; x_ldc = dc; x_prog_rc = rc; cur_note(rc); if (x_rcn != i) { x_rcn = i; x_fsv[0] = x_rc[i].fs[0]; x_fsv[1] = x_rc[i].fs[1]; } restate(); step('S', (DWORD)(ULONG_PTR)w, (DWORD)(ULONG_PTR)dc); return TRUE; }
    if (x_lw) { x_lw = NULL; x_windrawn = 0; }
    if (!rc) { BOOL k; x_prog_rc = NULL; k = wglMakeCurrent(dc, rc); step('0', (DWORD)(ULONG_PTR)dc, k); return k; }
    for (i = 0; i < 24; i++) if (x_rc[i].w && x_rc[i].rc != x_rc[i].of && !IsWindow(x_rc[i].w) && !(i == x_ar && IsWindow(x_rc[i].c))) {      /* its window is gone: give its buffers back */
        if (i == x_rcn) { mc(NULL, NULL); x_rcn = -1; }
        { BOOL k = REAL(T_DEL, OGL_wglDeleteContext)(x_rc[i].rc); step('d', (DWORD)(ULONG_PTR)x_rc[i].w, (DWORD)(ULONG_PTR)x_rc[i].rc); static LONG n; if (InterlockedIncrement(&n) <= 30) lprintf("gl32: window %08lx is gone, its context deleted: %d\r\n", (DWORD)(ULONG_PTR)x_rc[i].w, k); } ZeroMemory(&x_rc[i], sizeof x_rc[0]); }
    for (i = 0; i < 24; i++) { if (x_rc[i].w && x_rc[i].w == w && x_rc[i].of == rc) break; if (!x_rc[i].w && f < 0) f = i; }
    if (i == 24 && w) {
        /* ANGLE makes a hidden window of the default size only to have a DC; ATI's driver gives it buffers all the same (3 to 6 of 25 MB). Smaller, before that:
         * menus and bubbles are drawn in it (soft windows). */
        char cl[80] = ""; RECT q = { 0, 0, 0, 0 }; GetClassNameA(w, cl, 80); GetClientRect(w, &q);
        lprintf("gl32: new window %08lx \"%s\" %ldx%ld, %s\r\n", (DWORD)(ULONG_PTR)w, cl, q.right, q.bottom, IsWindowVisible(w) ? "visible" : "hidden");
        cl[16] = 0; if (win9x() && !lstrcmpA(cl, "ANGLE DisplayWGL") && !IsWindowVisible(w) && q.right > 0) { RECT z; GetWindowRect(w, &z); SetWindowPos(w, NULL, 0, 0, z.right - z.left - q.right + SOFT_W, z.bottom - z.top - q.bottom + SOFT_H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); GetClientRect(w, &q); lprintf("gl32: made %ldx%ld\r\n", q.right, q.bottom); }
    }
    if (i == 24) {
        if (f < 0) for (f = 0; f < 23 && (IsWindow(x_rc[f].w) || x_rc[f].rc == x_rc[f].of || f == x_rcn); f++) ;
        else { int k, first = 1; for (k = 0; k < 24; k++) if (x_rc[k].w && x_rc[k].of == rc) first = 0; if (first) { x_rc[f].w = w; x_rc[f].of = x_rc[f].rc = rc; i = f; } }
        if (i == 24) {
            HGLRC c; if (x_rc[f].w && x_rc[f].rc != x_rc[f].of) REAL(T_DEL, OGL_wglDeleteContext)(x_rc[f].rc);
            ZeroMemory(&x_rc[f], sizeof x_rc[0]); if (w && fa_want(w)) { int pf = GetPixelFormat(dc), old = fa_area && IsWindow(fa_area); HWND a = old ? fa_area : fa_make(w); HDC e = old ? fa_adc : a ? GetDC(a) : NULL; PIXELFORMATDESCRIPTOR pd; if (e && pf && (old || (DescribePixelFormat(e, pf, sizeof pd, &pd) && SetPixelFormat(e, pf, &pd)))) { x_rc[f].c = fa_area = a; x_rc[f].cdc = fa_adc = e; x_ar = f; x_adc = dc; fa_watch(w); if (old) fa_to(w); } lprintf("gl32: window %08lx gets the drawing area %08lx, format %d: %d\r\n", (DWORD)(ULONG_PTR)w, (DWORD)(ULONG_PTR)a, pf, x_rc[f].c != NULL); }
            c = w ? REAL(T_CC, OGL_wglCreateContext)(x_rc[f].c ? x_rc[f].cdc : dc) : NULL;
            if (c && !REAL(T_SH, OGL_wglShareLists)(rc, c)) { lprintf("gl32: a context for window %08lx does not share (error %lu)\r\n", (DWORD)(ULONG_PTR)w, GetLastError()); REAL(T_DEL, OGL_wglDeleteContext)(c); c = NULL; }
            lprintf("gl32: window %08lx gets context %08lx\r\n", (DWORD)(ULONG_PTR)w, (DWORD)(ULONG_PTR)c);
            if (!c) { x_prog_rc = rc; x_rcn = -1; r = mc(dc, rc); cur_note(r ? rc : NULL); restate(); return r; }
            x_rc[f].w = w; x_rc[f].of = rc; x_rc[f].rc = c; i = f;
        }
    }
    if (x_rc[i].c) dc = x_rc[i].cdc;
    r = mc(dc, x_rc[i].rc); if (!r) { lprintf("gl32: wglMakeCurrent for window %08lx failed (error %lu)\r\n", (DWORD)(ULONG_PTR)w, GetLastError()); return r; }
    cur_note(rc);
    if (x_stat) { int k = stat_i(); if (k >= 0) x_ws[k].mc++; stat_mem(); }
    step('m', (DWORD)(ULONG_PTR)w, (DWORD)(ULONG_PTR)dc); x_rc[i].dc = dc; x_prog_rc = rc; if (i != x_rcn) { x_rcn = i; x_windrawn = x_rc[i].drawn; x_fsv[0] = x_rc[i].fs[0]; x_fsv[1] = x_rc[i].fs[1]; restate(); }
    return r;
}
static HGLRC WINAPI y_wglGetCurrentContext(void) { return x_prog_rc; }
static int x_drop(void) { typedef BOOL (WINAPI *T_DEL)(HGLRC); int i, n = 0; for (i = 0; i < 24; i++) if (x_rc[i].w && x_rc[i].rc != x_rc[i].of) n += REAL(T_DEL, OGL_wglDeleteContext)(x_rc[i].rc); return n; }      /* GfxExEnding */
static BOOL WINAPI y_wglDeleteContext(HGLRC rc) { if (x_ar >= 0 && x_rc[x_ar].of == rc) x_ar = -1; typedef BOOL (WINAPI *T_DEL)(HGLRC); int i; for (i = 0; i < 24; i++) if (x_rc[i].w && x_rc[i].of == rc) { if (x_rc[i].rc != rc) REAL(T_DEL, OGL_wglDeleteContext)(x_rc[i].rc); ZeroMemory(&x_rc[i], sizeof x_rc[0]); if (x_rcn == i) x_rcn = -1; } return wglDeleteContext(rc); }
static void WINAPI y_glDrawBuffer(GLenum b) { (void)b; } static void WINAPI y_glDrawBuffers(int n, const GLenum *b) { (void)n; (void)b; }

/* ------------------------------------------------------------------ queries, fences, limits */
static void *WINAPI y_glFenceSync(GLenum c, unsigned f) { (void)c; (void)f; step('f', x_cur_fb, x_windrawn); stat_pic(); if (x_windrawn) { sized(); dmg_done(); } { static int bad; bad = x_ms > 400 ? bad + 1 : 0; x_ms = 0; if (bad >= 4 && !x_nofx) { x_nofx = 1; lputs("gl32: framebuffers take over 0.4 s per picture: left out from now on\r\n"); } } x_windrawn = 0; x_dir = 0; x_comp = 0; x_sv.w = 0; vs(); return (void *)1; }
static GLenum WINAPI y_glClientWaitSync(void *s, unsigned f, unsigned __int64 t) { (void)s; (void)f; (void)t; return 0x911A; }
static void WINAPI y_glWaitSync(void *s, unsigned f, unsigned __int64 t) { (void)s; (void)f; (void)t; }
static void WINAPI y_glGetSynciv(void *s, GLenum p, int n, int *l, int *v) { (void)s; if (n > 0 && v) *v = p == 0x9114 ? 0x9119 : p == 0x9112 ? 0x9116 : 0; if (l) *l = 1; }
static BYTE WINAPI y_glIsSync(void *s) { return s != NULL; }
static void WINAPI y_glGetQueryObjectuiv(unsigned q, GLenum p, unsigned *v) { (void)q; *v = p == 0x8867; } static void WINAPI y_glGetQueryiv(GLenum t, GLenum p, int *v) { (void)t; (void)p; *v = 0; }
static const char *const XEXT[] = { "GL_ARB_vertex_buffer_object", "GL_EXT_framebuffer_object", "GL_EXT_bgra", "GL_ARB_ES2_compatibility", "GL_ARB_instanced_arrays" };      /* the last: without it ANGLE takes the number of fragment uniforms before it has asked for it (0) */
#define NXEXT ((int)(sizeof XEXT / sizeof XEXT[0]))
static int limit(GLenum n, int *v)
{
    static const struct { WORD e; int v; } L[] = { {0x821B,3},{0x821C,2},{0x821D,NXEXT},{0x821E,0},{0x9126,2},{0x8824,1},{0x8872,8},{0x8B4C,0},{0x8B4D,16},{0x8869,16},{0x8B4A,1024},{0x8B49,1024},{0x8B4B,32},{0x8DFB,256},{0x8DFD,256},{0x8DFC,8},
        {0x9122,64},{0x9125,64},{0x8D57,0},{0x84E8,2048},{0x8CDF,1},{0x88FF,256},{0x8904,-8},{0x8905,7},{0x8A2B,12},{0x8A2C,0},{0x8A2D,12},{0x8A2E,24},{0x8A2F,24},{0x8A30,16384},{0x8A31,1024},{0x8A32,0},{0x8A33,1024},{0x8A34,256},{0x8C29,0},{0x8C2B,0},
        {0x8C8A,64},{0x8C8B,4},{0x8C80,4},{0x851C,256},{0x84F8,0},{0x8073,16},{0x8E59,1},{0x910E,1},{0x910F,1},{0x9110,1},{0x9111,0},{0x8D6B,65535},{0x87FE,0},{0x80E8,65536},{0x80E9,65536},{0x84FD,2},{0x8F9D,0},{0x8919,0},{0x85B5,0},{0x8514,0} };
    int i; for (i = 0; i < (int)(sizeof L / sizeof L[0]); i++) if (L[i].e == n) { *v = L[i].v; return 1; }
    if (n == 0x8CA6 || n == 0x8CAA) { *v = x_cur_fb; return 1; } if (n == 0x8069) { *v = x_bound[x_act]; return 1; } if (n == 0x8894) { *v = x_abuf; return 1; } if (n == 0x8895) { *v = x_ebuf; return 1; } if (n == 0x8B8D) { *v = x_prog; return 1; } if (n == 0x8CA7 || n == 0x88EF || n == 0x88ED || n == 0x8A28) { *v = 0; return 1; } if (n == 0x84E0) { *v = 0x84C0 + x_act; return 1; }
    return 0;
}
static void WINAPI y_glGetIntegerv(GLenum n, int *v) { if (!limit(n, v)) { if (n > 0x8500) { XW("gl32: glGetIntegerv(%04x): 0\r\n", n); *v = 0; } else REAL(T_GI, OGL_glGetIntegerv)(n, v); } }
static void WINAPI y_glGetInteger64v(GLenum n, __int64 *v) { int k = 0; y_glGetIntegerv(n, &k); *v = k; }
static void WINAPI y_glGetFloatv(GLenum n, float *v) { int k; typedef void (WINAPI *T)(GLenum, float *); if (n == 0x846D || n == 0x846E) { v[0] = v[1] = 1; return; } if (limit(n, &k)) *v = (float)k; else REAL(T, OGL_glGetFloatv)(n, v); }
static void WINAPI y_glGetBooleanv(GLenum n, BYTE *v) { int k; typedef void (WINAPI *T)(GLenum, BYTE *); if (limit(n, &k)) *v = k != 0; else REAL(T, OGL_glGetBooleanv)(n, v); }
static void WINAPI y_glGetShaderPrecisionFormat(GLenum s, GLenum t, int *r, int *p) { (void)s; if (t < 0x8DF3) { r[0] = r[1] = 127; *p = 23; } else { r[0] = 31; r[1] = 30; *p = 0; } }
static const char *WINAPI y_glGetStringi(GLenum n, unsigned i) { return n == 0x1F03 && i < NXEXT ? XEXT[i] : NULL; }
static const GLubyte *WINAPI y_glGetString(GLenum n)
{
    typedef const GLubyte *(WINAPI *T)(GLenum); static char ver[120], ext[200]; int i;
    if (n == GL_VERSION) { wsprintfA(ver, "3.2.0 GfxEx (driver %.80s)", (const char *)REAL(T, OGL_glGetString)(n)); return (const GLubyte *)ver; }
    if (n == GL_SHADING_LANGUAGE_VERSION) return (const GLubyte *)"1.50 GfxEx";
    if (n == GL_EXTENSIONS) { ext[0] = 0; for (i = 0; i < NXEXT; i++) { lstrcatA(ext, XEXT[i]); lstrcatA(ext, " "); } return (const GLubyte *)ext; }
    return REAL(T, OGL_glGetString)(n);
}
/* ANGLE wants 24 bits of depth and 8 of stencil with every window; its program draws flat. On a card with 32 MB that is the difference between
 * pictures drawn by the card and by the processor: the format with the least of both, else as the driver chooses. */
static BOOL WINAPI y_wglChoosePixelFormatARB(HDC dc, const int *ia, const float *fa, UINT mx, int *out, UINT *n)
{
    typedef BOOL (WINAPI *TC)(HDC, const int *, const float *, UINT, int *, UINT *); typedef int (WINAPI *TD)(HDC, int, UINT, PIXELFORMATDESCRIPTOR *); TD ds = REAL(TD, OGL_wglDescribePixelFormat); TC f = (TC)rp("wglChoosePixelFormatARB");
    PIXELFORMATDESCRIPTOR d; int i, best = 0, bits = 999, cnt = ds(dc, 1, sizeof d, &d);
    for (i = 1; i <= cnt && i < 300; i++) { DWORD w = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; int c; ZeroMemory(&d, sizeof d); if (!ds(dc, i, sizeof d, &d) || (d.dwFlags & w) != w || (d.dwFlags & (PFD_GENERIC_FORMAT | PFD_STEREO)) || d.iPixelType || d.cRedBits != 8 || d.cAlphaBits != 8) continue; c = d.cDepthBits + d.cStencilBits + d.cAccumBits + 32 * d.cAuxBuffers; if (c < bits) { bits = c; best = i; } }
    if (!best) return f ? f(dc, ia, fa, mx, out, n) : FALSE;
    ds(dc, best, sizeof d, &d); lprintf("gl32: window format %d of %d: colour %d alpha %d depth %d stencil %d flags %08lx\r\n", best, cnt, d.cColorBits, d.cAlphaBits, d.cDepthBits, d.cStencilBits, d.dwFlags);
    if (mx && out) out[0] = best; if (n) *n = 1; return TRUE;
}
static HGLRC WINAPI y_wglCreateContextAttribsARB(HDC dc, HGLRC sh, const int *a)
{
    int i, maj = 1, min = 0, pr = 0; HGLRC r = NULL; for (i = 0; a && a[i]; i += 2) { if (a[i] == 0x2091) maj = a[i + 1]; else if (a[i] == 0x2092) min = a[i + 1]; else if (a[i] == 0x9126) pr = a[i + 1]; }
    if (!(pr & 5) && maj * 10 + min <= 32) { r = wglCreateContext(dc); if (r && sh) wglShareLists(sh, r); }
    lprintf("wglCreateContextAttribsARB(%d.%d, profile %x) -> %08lx\r\n", maj, min, pr, (DWORD)(ULONG_PTR)r); if (!r) SetLastError(0xC0072095); return r;
}
static const char *y_wglext(const char *r) { static char b[1500]; if (!b[0]) { lstrcpynA(b, r ? r : "", 1400); lstrcatA(b, " WGL_ARB_create_context WGL_ARB_create_context_profile"); } return b; }
static const char *WINAPI y_wglGetExtensionsStringARB(HDC dc) { typedef const char *(WINAPI *T)(HDC); T f = (T)rp("wglGetExtensionsStringARB"); return y_wglext(f ? f(dc) : NULL); }
static const char *WINAPI y_wglGetExtensionsStringEXT(void) { typedef const char *(WINAPI *T)(HDC); typedef HDC (WINAPI *T_DC)(void); T f = (T)rp("wglGetExtensionsStringARB"); return y_wglext(f ? f(REAL(T_DC, OGL_wglGetCurrentDC)()) : NULL); }

static void WINAPI y_glUniform2i(int l, int a, int b) { int v[2] = { a, b }; uset(l, 2, 1, NULL, v); } static void WINAPI y_glUniform3i(int l, int a, int b, int c) { int v[3] = { a, b, c }; uset(l, 3, 1, NULL, v); } static void WINAPI y_glUniform4i(int l, int a, int b, int c, int d) { int v[4] = { a, b, c, d }; uset(l, 4, 1, NULL, v); }
static void WINAPI y_glVertexAttrib1f(unsigned i, float a) { y_glVertexAttrib4f(i, a, 0, 0, 1); } static void WINAPI y_glVertexAttrib2f(unsigned i, float a, float b) { y_glVertexAttrib4f(i, a, b, 0, 1); } static void WINAPI y_glVertexAttrib3f(unsigned i, float a, float b, float c) { y_glVertexAttrib4f(i, a, b, c, 1); }
static void WINAPI y_glVertexAttrib1fv(unsigned i, const float *v) { y_glVertexAttrib4f(i, v[0], 0, 0, 1); } static void WINAPI y_glVertexAttrib2fv(unsigned i, const float *v) { y_glVertexAttrib4f(i, v[0], v[1], 0, 1); } static void WINAPI y_glVertexAttrib3fv(unsigned i, const float *v) { y_glVertexAttrib4f(i, v[0], v[1], v[2], 1); }
static void WINAPI y_glClearBufferfv(GLenum b, int d, const float *v) { typedef void (WINAPI *T)(float, float, float, float); typedef void (WINAPI *TG)(GLenum, float *); float o[4]; if (b != 0x1800 || d) return; REAL(TG, OGL_glGetFloatv)(0x0C22, o); REAL(T, OGL_glClearColor)(v[0], v[1], v[2], v[3]); y_glClear(0x4000); REAL(T, OGL_glClearColor)(o[0], o[1], o[2], o[3]); }
static void WINAPI y_glGetFramebufferAttachmentParameteriv(GLenum t, GLenum a, GLenum p, int *v) { (void)t; (void)a; *v = p == 0x8CD0 ? (x_cur_fb && x_fb[x_cur_fb].tex ? 0x1702 : 0) : p == 0x8CD1 ? (int)x_fb[x_cur_fb].tex : p == 0x8211 ? 0x8C17 : p == 0x8210 ? 0x2601 : p >= 0x8212 && p <= 0x8215 ? 8 : 0; }
/* what else ANGLE looks up: a function of the right size that only says its name, once or twice */
void __cdecl gl32_stub(const char *n) __asm__("_gl32_stub");
void __cdecl gl32_stub(const char *n) { XW("gl32: %s called: nothing behind it\r\n", n); }
#define S(n, b) __asm__(".text\n_gs_" #n ": pushl $1f\n call _gl32_stub\n addl $4, %esp\n xorl %eax, %eax\n ret $" #b "\n1: .asciz \"" #n "\"\n");
#include "gl32_stubs.h"
#undef S
#define S(n, b) extern char gs_##n[] __asm__("_gs_" #n);
#include "gl32_stubs.h"
#undef S
static const struct { const char *n; void *f; } X_STUB[] = {
#define S(n, b) { #n, gs_##n },
#include "gl32_stubs.h"
#undef S
};
#define X(n) { #n, (void *)y_##n }
static const struct { const char *n; void *f; } X_FN[] = {
    X(glTexImage2D), X(glTexSubImage2D), X(glCopyTexSubImage2D), X(glReadPixels), X(glCopyTexImage2D), X(glBindTexture), X(glActiveTexture), X(glGenTextures), X(glDeleteTextures), X(glTexParameteri), X(glTexParameterf), X(glTexParameteriv), X(glTexParameterfv), X(glPixelStorei),
    X(glGenBuffers), X(glDeleteBuffers), X(glBindBuffer), X(glBufferData), X(glBufferSubData), X(glMapBufferRange), X(glMapBuffer), X(glUnmapBuffer), X(glGenVertexArrays), X(glBindVertexArray), { "glDeleteVertexArrays", (void *)y_glVoid2 },
    X(glCreateShader), X(glShaderSource), X(glCompileShader), X(glGetShaderiv), { "glGetShaderInfoLog", (void *)y_glGetInfoLog }, { "glGetProgramInfoLog", (void *)y_glGetInfoLog }, X(glDeleteShader), X(glCreateProgram), X(glDeleteProgram), X(glAttachShader), X(glDetachShader),
    X(glBindAttribLocation), X(glGetAttribLocation), X(glLinkProgram), X(glGetProgramiv), X(glUseProgram), X(glGetUniformLocation), { "glValidateProgram", (void *)y_glVoid1 }, { "glBindFragDataLocation", (void *)y_glVoid3 }, { "glProgramParameteri", (void *)y_glVoid3 },
    X(glUniform1f), X(glUniform2f), X(glUniform3f), X(glUniform4f), X(glUniform1i), X(glUniform2i), X(glUniform3i), X(glUniform4i), X(glVertexAttrib1f), X(glVertexAttrib2f), X(glVertexAttrib3f), X(glVertexAttrib1fv), X(glVertexAttrib2fv), X(glVertexAttrib3fv), X(glClearBufferfv), X(glGetFramebufferAttachmentParameteriv), X(glUniform1fv), X(glUniform2fv), X(glUniform3fv), X(glUniform4fv), X(glUniform1iv), X(glUniform2iv), X(glUniform3iv), X(glUniform4iv), X(glUniformMatrix2fv), X(glUniformMatrix3fv), X(glUniformMatrix4fv),
    X(glVertexAttribPointer), X(glEnableVertexAttribArray), X(glDisableVertexAttribArray), X(glVertexAttrib4f), X(glVertexAttrib4fv), { "glVertexAttribIPointer", (void *)y_glVoid5 }, X(glVertexAttribDivisor), { "glVertexAttribDivisorARB", (void *)y_glVertexAttribDivisor }, X(glDrawArraysInstanced), { "glDrawArraysInstancedARB", (void *)y_glDrawArraysInstanced }, X(glDrawElementsInstanced), { "glDrawElementsInstancedARB", (void *)y_glDrawElementsInstanced },
    X(glDrawArrays), X(glDrawElements), X(glDrawRangeElements), X(glBindFramebuffer), X(glBlitFramebuffer), X(glGenFramebuffers), X(glDeleteFramebuffers), X(glFramebufferTexture2D), X(glFramebufferRenderbuffer), X(glCheckFramebufferStatus),
    { "glGenRenderbuffers", (void *)y_glGenNames }, { "glDeleteRenderbuffers", (void *)y_glVoid2 }, { "glBindRenderbuffer", (void *)y_glVoid2 }, { "glRenderbufferStorage", (void *)y_glVoid4 }, { "glRenderbufferStorageMultisample", (void *)y_glVoid5 },
    X(glViewport), X(glClear), X(glEnable), X(glDisable), X(glBlendFuncSeparate), { "glBlendEquation", (void *)y_glVoid1 }, { "glBlendEquationSeparate", (void *)y_glVoid2 }, { "glBlendColor", (void *)y_glVoid4 }, { "glSampleCoverage", (void *)y_glVoid2 }, { "glPrimitiveRestartIndex", (void *)y_glVoid1 }, { "glClampColor", (void *)y_glVoid2 }, { "glProvokingVertex", (void *)y_glVoid1 },
    { "glStencilFuncSeparate", (void *)y_glVoid4 }, { "glStencilMaskSeparate", (void *)y_glVoid2 }, { "glStencilOpSeparate", (void *)y_glVoid4 }, { "glGenerateMipmap", (void *)y_glVoid1 }, X(glDrawBuffer), { "glReadBuffer", (void *)y_glVoid1 }, X(glDrawBuffers), { "glPolygonOffset", (void *)y_glVoid2 },
    X(glFenceSync), X(glClientWaitSync), X(glWaitSync), X(glGetSynciv), X(glIsSync), { "glDeleteSync", (void *)y_glVoid1 }, { "glGenQueries", (void *)y_glGenNames }, { "glDeleteQueries", (void *)y_glVoid2 }, { "glBeginQuery", (void *)y_glVoid2 }, { "glEndQuery", (void *)y_glVoid1 }, X(glGetQueryObjectuiv), { "glGetQueryObjectiv", (void *)y_glGetQueryObjectuiv }, X(glGetQueryiv),
    { "glBindBufferBase", (void *)y_glVoid3 }, { "glBindBufferRange", (void *)y_glVoid5 },
    X(glGetShaderPrecisionFormat), { "glDepthRangef", (void *)y_glVoid2 }, { "glClearDepthf", (void *)y_glVoid1 }, { "glReleaseShaderCompiler", (void *)y_glVoid0 },
    X(glGetIntegerv), X(glGetInteger64v), X(glGetFloatv), X(glGetBooleanv), X(glGetStringi), X(glGetString), X(wglCreateContextAttribsARB), X(wglChoosePixelFormatARB), X(wglMakeCurrent), X(wglGetCurrentContext), X(wglDeleteContext), X(glBlendFunc), X(glScissor), X(glClearColor), X(glColorMask), X(wglGetExtensionsStringARB), X(wglGetExtensionsStringEXT) };
#undef X
static const char *const X_HIDE[] = { "wglDX", "wglCreateBuffer", "glDebug", "glTexStorage", "glProgramBinary", "glGetProgramBinary" };
/* 1: *f is this layer's answer (NULL = not there) */
static int gl32_proc(const char *n, void **f)
{
    int i; if ((ULONG_PTR)n <= 0xFFFF || !gl32_mode()) return 0;
    for (i = 0; i < (int)(sizeof X_FN / sizeof X_FN[0]); i++) if (!lstrcmpA(X_FN[i].n, n)) { *f = X_FN[i].f; return 1; }
    for (i = 0; i < (int)(sizeof X_HIDE / sizeof X_HIDE[0]); i++) if (starts(n, X_HIDE[i])) { *f = NULL; return 1; }
    if (n[0] == 'w') return 0;                              /* the driver's WGL extensions */
    for (i = 0; i < (int)(sizeof X_STUB / sizeof X_STUB[0]); i++) if (!lstrcmpA(X_STUB[i].n, n)) { *f = X_STUB[i].f; return 1; }
    *f = NULL; return 1;                                    /* OpenGL 1.1 names: ANGLE takes them from the exports; anything newer is not there */
}
