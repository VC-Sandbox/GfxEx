/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * ogl_jit.c - a shader's tree (ogl_gl32.c, CODE) as machine code. Part of ogl_gl32.c.
 *
 * ev() and run() walk the tree for every corner and every pixel of a mask: some 600 processor cycles a step, 40000 for a rounded rectangle. Here each step
 * becomes a few x87 instructions on fixed addresses: the variables stay where they are (CODE.st), what lies in between gets places of its own, numbers too. No SSE, no
 * registers kept from one step to the next, so there is little that can go wrong. A value is a list of addresses (JV); swizzles and constructors cost nothing.
 * What is rare is done by C functions called from the code. What is not known here (bad) goes on through ev(). GFXEX_JIT=0: off; 2: both ways, results compared.
 */
typedef struct { int n, c; float *p[16]; } JV;
typedef struct { BYTE *c; int n, cap; float *t; int nt, capt; CODE *k; int bad, *ret, nret; } JIT;
static EVC *x_je; static int x_jnc, x_jdis;
static void jb(JIT *j, int b) { if (j->n < j->cap) j->c[j->n++] = (BYTE)b; else j->bad = 1; }
static void jd(JIT *j, DWORD d) { jb(j, d); jb(j, d >> 8); jb(j, d >> 16); jb(j, d >> 24); }
static void jm(JIT *j, int a, int b, const void *p) { jb(j, a); jb(j, b); jd(j, (DWORD)(ULONG_PTR)p); }
static float *jt(JIT *j, int n) { float *p = j->t + j->nt; if (j->nt + n > j->capt) { j->bad = 2; return j->t; } j->nt += n; return p; }
static float *jk(JIT *j, float v) { float *p = jt(j, 1); *p = v; return p; }
#define FLD(p) jm(j, 0xD9, 0x05, p)
#define FSTP(p) jm(j, 0xD9, 0x1D, p)
#define FADD(p) jm(j, 0xD8, 0x05, p)
#define FMUL(p) jm(j, 0xD8, 0x0D, p)
#define FSUB(p) jm(j, 0xD8, 0x25, p)
#define FDIVR(p) jm(j, 0xD8, 0x3D, p)                       /* st = [p] / st */
#define LEDX(p) jm(j, 0x8B, 0x15, p)
#define SEDX(p) jm(j, 0x89, 0x15, p)
#define J2(a, b) (jb(j, a), jb(j, b))
static void jset(JIT *j, void *p, DWORD v) { jm(j, 0xC7, 0x05, p); jd(j, v); }
static void jcmp(JIT *j, const float *a, const float *b) { FLD(a); jm(j, 0xD8, 0x1D, b); J2(0xDF, 0xE0); jb(j, 0x9E); }     /* flags of a ? b: jb less, ja greater, je equal */
static int jj(JIT *j, int cc) { if (cc) { jb(j, 0x0F); jb(j, 0x80 | cc); } else jb(j, 0xE9); jd(j, 0); return j->n; }       /* a jump to be filled in: 0 always, 2 less, 3 not less, 4 equal, 5 not, 6 not greater, 7 greater */
static void jh(JIT *j, int at) { DWORD d = j->n - at; if (j->bad) return; CopyMemory(j->c + at - 4, &d, 4); }                 /* .. to here */
static void jback(JIT *j, int to) { jb(j, 0xE9); jd(j, to - (j->n + 4)); }
static void jmov(JIT *j, float *d, const float *s) { if (d != s) { LEDX(s); SEDX(d); } }
static float *jat(const JV *v, int i) { return v->p[v->n == 1 ? 0 : i]; }
static JV jtmp(JIT *j, int n, int c) { JV v; int i; float *p = jt(j, n); v.n = n; v.c = c; for (i = 0; i < 16; i++) v.p[i] = i < n ? p + i : p; return v; }
static JV jcopy(JIT *j, JV a) { JV v = jtmp(j, a.n, a.c); int i; for (i = 0; i < a.n; i++) jmov(j, v.p[i], a.p[i]); return v; }
static void jcall(JIT *j, const void *f, int na, const DWORD *a) { int i; for (i = na - 1; i >= 0; i--) { jb(j, 0x68); jd(j, a[i]); } jb(j, 0xB8); jd(j, (DWORD)(ULONG_PTR)f); J2(0xFF, 0xD0); J2(0x83, 0xC4); jb(j, 4 * na); }
/* called from the code */
static void __cdecl jx_tex(const float *s, const float *x, const float *y, float *d) { EVC *e = x_je; int u = (int)*s & 7, k; e->tc[u][0] = *x; e->tc[u][1] = *y; if (!e->seen[u]) { e->seen[u] = 1; e->ntex++; } for (k = 0; k < 4; k++) d[k] = e->tv[u][k]; }
static void __cdecl jx_fn(int f, int n, const float *a, const float *b, const float *c, float *o)
{
    int k; EVC *e = x_je;
    if (f == F_FWIDTH || f == F_DFDX || f == F_DFDY) {
        int q = e->fwk++; for (k = 0; k < n; k++) o[k] = 1; if (q > 3 || !e->fwm) return;
        if (e->fwm < 4) { for (k = 0; k < n && k < 4; k++) e->fw[e->fwm - 1][q][k] = a[k]; return; }
        for (k = 0; k < n && k < 4; k++) { float X = e->fw[1][q][k] - e->fw[0][q][k], Y = e->fw[2][q][k] - e->fw[0][q][k]; o[k] = f == F_DFDX ? X : f == F_DFDY ? Y : (X < 0 ? -X : X) + (Y < 0 ? -Y : Y); } return; }
    if (f == F_NORM) { float t = 0; for (k = 0; k < n; k++) t += a[k] * a[k]; t = t > 0 ? sqrt_f(t) : 0; for (k = 0; k < n; k++) o[k] = t > 0 ? a[k] / t : 0; return; }
    for (k = 0; k < n; k++) { float X = a[k], Y = b[k], Z = c[k]; switch (f) {
        case F_FLOOR: X = floor_f(X); break; case F_CEIL: X = -floor_f(-X); break; case F_FRACT: X = X - floor_f(X); break; case F_MOD: X = Y != 0 ? X - Y * floor_f(X / Y) : 0; break;
        case F_ISQRT: X = X > 0 ? 1 / sqrt_f(X) : 0; break; case F_SIGN: X = (float)(X > 0 ? 1 : X < 0 ? -1 : 0); break;
        case F_SMOOTH: Z = Y == X ? (Z < X ? 0 : 1) : (Z - X) / (Y - X); Z = Z < 0 ? 0 : Z > 1 ? 1 : Z; X = Z * Z * (3 - 2 * Z); break; } o[k] = X; }
}
/* does something in this part of the tree change a variable? (then what was read before must be put aside) */
static int jfx(CODE *c, int i) { NODE *d; int s; if (i < 0) return 0; d = &c->nd[i]; if (d->op == N_SET || d->op == N_UCALL) return 1; if (d->op == N_NUM || d->op == N_VAR) return 0; if (d->op == N_CTOR || d->op == N_CALL) { for (s = d->l; s >= 0; s = c->nd[s].next) if (jfx(c, c->nd[s].l)) return 1; return 0; } return jfx(c, d->l) || jfx(c, d->r) || (d->op == N_SEL && jfx(c, d->x)); }
static JV jev(JIT *j, int i); static void jrun(JIT *j, int i);
static int jzero(JIT *j, const float *v) { jb(j, 0xA1); jd(j, (DWORD)(ULONG_PTR)v); J2(0x01, 0xC0); return jj(j, 4); }                  /* jump if v is 0 */
static JV jidx(JIT *j, NODE *d)
{
    CODE *c = j->k; NODE *b = &c->nd[d->l], *q = &c->nd[d->r]; JV v, w, o; int k, ar = 0, cn; VAR *x = NULL; ZeroMemory(&o, sizeof o);
    if (b->op == N_VAR) { x = &c->v[b->x]; ar = x->cnt > 1; }
    if (q->op == N_NUM) {
        int m = (int)q->num;
        if (ar) { if (m < 0 || m >= x->cnt) m = 0; o.n = x->cn; o.c = x->cc; for (k = 0; k < 16; k++) o.p[k] = c->st + x->at + m * x->cn + (k < x->cn ? k : 0); o.c = 1; return o; }
        v = jev(j, d->l); if (v.c > 1) { int r = v.n / v.c; o.n = r; o.c = 1; for (k = 0; k < 16; k++) o.p[k] = v.p[(m * r + (k < r ? k : 0)) & 15]; return o; }
        o.n = o.c = 1; for (k = 0; k < 16; k++) o.p[k] = v.p[m & 3]; return o;
    }
    if (ar) { v.n = 0; } else { v = jev(j, d->l); if (v.c > 1) { j->bad = 3; return v; } v = jcopy(j, v); }
    w = jev(j, d->r); { float *t = jt(j, 1); FLD(w.p[0]); jm(j, 0xDB, 0x1D, t); jb(j, 0xA1); jd(j, (DWORD)(ULONG_PTR)t); }     /* an index is a whole number */
    if (!ar) { o = jtmp(j, 1, 1); jb(j, 0x83); jb(j, 0xE0); jb(j, 3); jb(j, 0x8B); jb(j, 0x14); jb(j, 0x85); jd(j, (DWORD)(ULONG_PTR)v.p[0]); SEDX(o.p[0]); return o; }
    cn = x->cn; o = jtmp(j, cn, 1); jb(j, 0x3D); jd(j, x->cnt); k = jj(j, 2); J2(0x31, 0xC0); jh(j, k); jb(j, 0x69); jb(j, 0xC0); jd(j, cn * 4);
    for (k = 0; k < cn; k++) { jb(j, 0x8B); jb(j, 0x90); jd(j, (DWORD)(ULONG_PTR)(c->st + x->at + k)); SEDX(o.p[k]); }
    return o;
}
static void jsel(JIT *j, float *o, const float *a, const float *b, int skip, const float *dflt, const float *alt) { int k; jcmp(j, a, b); LEDX(dflt); k = jj(j, skip); LEDX(alt); jh(j, k); SEDX(o); }     /* o = (a ? b, "skip" true) ? dflt : alt */
static void jclamp(JIT *j, float *o, const float *x, const float *lo, const float *hi) { int a, b; jcmp(j, x, lo); LEDX(lo); a = jj(j, 2); jcmp(j, x, hi); LEDX(hi); b = jj(j, 7); LEDX(x); jh(j, a); jh(j, b); SEDX(o); }
static JV jev(JIT *j, int i)
{
    CODE *c = j->k; NODE *d; JV a, b, o; int k, n; ZeroMemory(&o, sizeof o); o.n = o.c = 1;
    if (i < 0 || j->bad) { for (k = 0; k < 16; k++) o.p[k] = j->t; if (i < 0) j->bad = 4; return o; }
    d = &c->nd[i];
    switch (d->op) {
    case N_NUM: { float *p = jk(j, d->num); for (k = 0; k < 16; k++) o.p[k] = p; return o; }
    case N_VAR: { VAR *v = &c->v[d->x]; o.n = v->cn; o.c = v->cc; for (k = 0; k < 16; k++) o.p[k] = c->st + v->at + (k < v->cn ? k : 0); return o; }
    case N_SWZ: a = jev(j, d->l); o.n = d->swn; for (k = 0; k < 16; k++) o.p[k] = a.p[k < d->swn ? d->sw[k] : d->sw[0]]; return o;
    case N_IDX: return jidx(j, d);
    case N_NEG: a = jev(j, d->l); o = jtmp(j, a.n, a.c); for (k = 0; k < a.n; k++) { FLD(a.p[k]); J2(0xD9, 0xE0); FSTP(o.p[k]); } return o;
    case N_NOT: a = jev(j, d->l); o = jtmp(j, 1, 1); jset(j, o.p[0], 0x3F800000); k = jzero(j, a.p[0]); jset(j, o.p[0], 0); jh(j, k); return o;
    case N_SEL: {
        float *t = jt(j, 16); int z, e, m; a = jev(j, d->l); z = jzero(j, a.p[0]); a = jev(j, d->r); for (m = 0; m < a.n; m++) jmov(j, t + m, a.p[m]); e = jj(j, 0); jh(j, z);
        b = jev(j, d->x); for (m = 0; m < (a.n > b.n ? a.n : b.n); m++) jmov(j, t + m, jat(&b, m)); jh(j, e); if (b.n > a.n) j->bad = 5; o.n = a.n; o.c = a.c; for (k = 0; k < 16; k++) o.p[k] = t + (k < o.n ? k : 0); return o; }
    case N_AND: case N_OR: {
        int z, y; o = jtmp(j, 1, 1); jset(j, o.p[0], d->op == N_AND ? 0 : 0x3F800000); a = jev(j, d->l); z = jzero(j, a.p[0]);
        if (d->op == N_AND) { b = jev(j, d->r); y = jzero(j, b.p[0]); jset(j, o.p[0], 0x3F800000); jh(j, z); jh(j, y); }
        else { y = jj(j, 0); jh(j, z); b = jev(j, d->r); { int q = jzero(j, b.p[0]), w = jj(j, 0); jh(j, q); jset(j, o.p[0], 0); jh(j, w); } jh(j, y); }
        return o; }
    case N_SET: {
        NODE *l = &c->nd[d->l], *r = l; int m, clash = 0; b = jev(j, d->r); while (r->op == N_SWZ) r = &c->nd[r->l]; if (r->op == N_IDX) { if (c->nd[r->r].op != N_NUM || c->nd[r->l].op != N_VAR) { j->bad = 6; return b; } } else if (r->op != N_VAR) { j->bad = 6; return b; }
        a = jev(j, d->l); for (k = 0; k < a.n; k++) for (m = 0; m < a.n; m++) if (m != k && jat(&b, m) == a.p[k]) clash = 1;
        if (clash) b = jcopy(j, b);
        for (k = 0; k < a.n; k++) jmov(j, a.p[k], jat(&b, k)); return b; }
    case N_CTOR: {
        int m = 0, s; float *z = jk(j, 0), *one = jk(j, 1); o.n = d->a; o.c = d->b; for (k = 0; k < 16; k++) o.p[k] = z;
        for (s = d->l; s >= 0 && m < d->a; s = c->nd[s].next) {
            int later = 0, q; for (q = c->nd[s].next; q >= 0; q = c->nd[q].next) later |= jfx(c, c->nd[q].l);
            a = jev(j, c->nd[s].l); if (later) a = jcopy(j, a);
            if (s == d->l && c->nd[s].next < 0) {
                if (d->b > 1) { int R = d->a / d->b, x, y; if (a.c > 1) { int r2 = a.n / a.c; for (x = 0; x < d->b; x++) for (y = 0; y < R; y++) o.p[x * R + y] = x < a.c && y < r2 ? a.p[x * r2 + y] : x == y ? one : z; return o; } if (a.n == 1) { for (k = 0; k < d->a; k++) o.p[k] = k / R == k % R ? a.p[0] : z; return o; } }
                if (a.n == 1) { for (k = 0; k < 16; k++) o.p[k] = a.p[0]; return o; } }
            for (k = 0; k < a.n && m < d->a; k++) o.p[m++] = a.p[k]; }
        return o; }
    case N_UCALL: {
        UFN *f = &c->fn[d->a]; JV g[8]; int s, m = 0, q, rt[64], *or = j->ret, on = j->nret; static int deep; if (deep > 6) { j->bad = 7; return o; }
        for (s = d->l; s >= 0 && m < 8; s = c->nd[s].next) { g[m] = jcopy(j, jev(j, c->nd[s].l)); m++; }
        for (q = 0; q < m && q < f->np; q++) { VAR *v = &c->v[f->par[q]]; for (k = 0; k < v->cn; k++) jmov(j, c->st + v->at + k, g[q].p[k]); }
        deep++; j->ret = rt; j->nret = 0; jrun(j, f->root); for (q = 0; q < j->nret; q++) jh(j, rt[q]); j->ret = or; j->nret = on; deep--;
        if (f->ret >= 0) { VAR *v = &c->v[f->ret]; a.n = v->cn; a.c = v->cc; for (k = 0; k < 16; k++) a.p[k] = c->st + v->at + (k < v->cn ? k : 0); return jcopy(j, a); }
        o = jtmp(j, 1, 1); return o; }
    case N_CALL: {
        JV g[3]; int s, m = 0, f = d->a, q; float *z = jk(j, 0), *one = jk(j, 1);
        if (f == F_TEX || f == F_TEX2) {
            NODE *u = &c->nd[c->nd[d->l].l]; DWORD w[4]; if (u->op != N_VAR || c->v[u->x].kind != 4) { j->bad = 8; return o; } a = jev(j, c->nd[c->nd[d->l].next].l); o = jtmp(j, 4, 1);
            w[0] = (DWORD)(ULONG_PTR)(c->st + c->v[u->x].at); w[1] = (DWORD)(ULONG_PTR)a.p[0]; w[2] = (DWORD)(ULONG_PTR)a.p[a.n > 1 ? 1 : 0]; w[3] = (DWORD)(ULONG_PTR)o.p[0]; jcall(j, jx_tex, 4, w); return o; }
        for (q = 0; q < 3; q++) { g[q].n = g[q].c = 1; for (k = 0; k < 16; k++) g[q].p[k] = z; }
        for (s = d->l; s >= 0 && m < 3; s = c->nd[s].next) { int later = 0; for (q = c->nd[s].next; q >= 0; q = c->nd[q].next) later |= jfx(c, c->nd[q].l); g[m] = jev(j, c->nd[s].l); if (later) g[m] = jcopy(j, g[m]); m++; }
        n = g[0].n; if (m > 1 && g[1].n > n) n = g[1].n; if (m > 2 && g[2].n > n) n = g[2].n;
#define X(k) jat(&g[0], k)
#define Y(k) jat(&g[1], k)
#define Z(k) jat(&g[2], k)
        switch (f) {
        case F_CLAMP: { int e1 = 0, e2 = 0; o = jtmp(j, n, 1); if (n <= 2) { jb(j, 0xA1); jd(j, (DWORD)(ULONG_PTR)&x_jnc); J2(0x85, 0xC0); e1 = jj(j, 4); for (k = 0; k < n; k++) jmov(j, o.p[k], X(k)); e2 = jj(j, 0); jh(j, e1); } for (k = 0; k < n; k++) jclamp(j, o.p[k], X(k), Y(k), Z(k)); if (n <= 2) jh(j, e2); return o; }
        case F_SAT: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jclamp(j, o.p[k], X(k), z, one); return o;
        case F_MAX: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 7, X(k), Y(k)); return o;
        case F_MIN: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 2, X(k), Y(k)); return o;
        case F_ABS: o = jtmp(j, n, 1); for (k = 0; k < n; k++) { FLD(X(k)); J2(0xD9, 0xE1); FSTP(o.p[k]); } return o;
        case F_MIX: o = jtmp(j, n, 1); for (k = 0; k < n; k++) { FLD(Y(k)); FSUB(X(k)); FMUL(Z(k)); FADD(X(k)); FSTP(o.p[k]); } return o;
        case F_SQRT: o = jtmp(j, n, 1); for (k = 0; k < n; k++) { jset(j, o.p[k], 0); jcmp(j, X(k), z); s = jj(j, 6); FLD(X(k)); J2(0xD9, 0xFA); FSTP(o.p[k]); jh(j, s); } return o;
        case F_STEP: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], Y(k), X(k), 2, z, one); return o;
        case F_LT: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 2, one, z); return o; case F_GT: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 7, one, z); return o;
        case F_LE: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 6, one, z); return o; case F_GE: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 3, one, z); return o;
        case F_EQ: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 4, one, z); return o; case F_NE: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), Y(k), 5, one, z); return o;
        case F_NOT: o = jtmp(j, n, 1); for (k = 0; k < n; k++) jsel(j, o.p[k], X(k), z, 4, one, z); return o;
        case F_ANY: case F_ALL: o = jtmp(j, 1, 1); jset(j, o.p[0], f == F_ANY ? 0 : 0x3F800000); for (k = 0; k < g[0].n; k++) { jcmp(j, X(k), z); s = jj(j, f == F_ANY ? 4 : 5); jset(j, o.p[0], f == F_ANY ? 0x3F800000 : 0); jh(j, s); } return o;
        case F_TRANS: { int R = g[0].n / g[0].c, x, y; o = g[0]; o.c = R; for (x = 0; x < g[0].c; x++) for (y = 0; y < R; y++) o.p[y * g[0].c + x] = g[0].p[x * R + y]; return o; }
        case F_LEN: case F_DOT: case F_DIST: o = jtmp(j, 1, 1); for (k = 0; k < n; k++) { FLD(X(k)); if (f == F_DOT) FMUL(Y(k)); else { if (f == F_DIST) FSUB(Y(k)); J2(0xD8, 0xC8); } if (k) J2(0xDE, 0xC1); } if (f != F_DOT) J2(0xD9, 0xFA); FSTP(o.p[0]); return o;
        case F_FLOOR: case F_CEIL: case F_FRACT: case F_MOD: case F_ISQRT: case F_SIGN: case F_SMOOTH: case F_NORM: case F_FWIDTH: case F_DFDX: case F_DFDY: {
            DWORD w[6]; JV t[3]; o = jtmp(j, n, 1); w[0] = f; w[1] = n; for (q = 0; q < 3; q++) { t[q] = jtmp(j, n, 1); if (q < m) for (k = 0; k < n; k++) jmov(j, t[q].p[k], jat(&g[q], k)); w[2 + q] = (DWORD)(ULONG_PTR)t[q].p[0]; } w[5] = (DWORD)(ULONG_PTR)o.p[0]; jcall(j, jx_fn, 6, w); return o; }
        default: return g[0]; }
#undef X
#undef Y
#undef Z
        }
    case N_ADD: case N_SUB: case N_MUL: case N_DIV: case N_EQ: case N_NE: case N_LT: case N_GT: case N_LE: case N_GE: break;
    default: j->bad = 9; return o; }
    a = jev(j, d->l); if (jfx(c, d->r)) a = jcopy(j, a); b = jev(j, d->r);
    if (d->op == N_MUL && (a.c > 1 || b.c > 1) && a.n > 1 && b.n > 1) {
        int x, y, z, R, I, C;                              /* columns: a is R x I (or a row), b is I x C (or one column) */
        if (a.c > 1) { R = a.n / a.c; I = a.c; C = b.c > 1 ? b.c : 1; o = jtmp(j, R * C, C); for (x = 0; x < C; x++) for (y = 0; y < R; y++) { for (z = 0; z < I; z++) { FLD(a.p[z * R + y]); FMUL(b.p[x * I + z]); if (z) J2(0xDE, 0xC1); } FSTP(o.p[x * R + y]); } return o; }
        R = b.n / b.c; o = jtmp(j, b.c, 1); for (x = 0; x < b.c; x++) { for (z = 0; z < R; z++) { FLD(a.p[z]); FMUL(b.p[x * R + z]); if (z) J2(0xDE, 0xC1); } FSTP(o.p[x]); } return o; }
    n = a.n > b.n ? a.n : b.n;
    switch (d->op) {
    case N_ADD: case N_SUB: case N_MUL: o = jtmp(j, n, a.c > b.c ? a.c : b.c); for (k = 0; k < n; k++) { FLD(jat(&a, k)); if (d->op == N_ADD) FADD(jat(&b, k)); else if (d->op == N_SUB) FSUB(jat(&b, k)); else FMUL(jat(&b, k)); FSTP(o.p[k]); } return o;
    case N_DIV: { float *z = jk(j, 0); o = jtmp(j, n, a.c > b.c ? a.c : b.c); for (k = 0; k < n; k++) { int s; jset(j, o.p[k], 0); jcmp(j, jat(&b, k), z); s = jj(j, 4); FLD(jat(&b, k)); FDIVR(jat(&a, k)); FSTP(o.p[k]); jh(j, s); } return o; }
    case N_EQ: case N_NE: o = jtmp(j, 1, 1); jset(j, o.p[0], d->op == N_EQ ? 0x3F800000 : 0); for (k = 0; k < n; k++) { int s; jcmp(j, jat(&a, k), jat(&b, k)); s = jj(j, 4); jset(j, o.p[0], d->op == N_EQ ? 0 : 0x3F800000); jh(j, s); } return o;
    }
    { float *z = jk(j, 0), *one = jk(j, 1); o = jtmp(j, 1, 1); jsel(j, o.p[0], a.p[0], b.p[0], d->op == N_LT ? 2 : d->op == N_GT ? 7 : d->op == N_LE ? 6 : 3, one, z); return o; }
}
static int x_jend[64], x_jnend;                             /* discard: to the very end */
static void jrun(JIT *j, int i)
{
    CODE *c = j->k; NODE *d; int s; if (i < 0 || j->bad) return; d = &c->nd[i];
    if (d->op == S_SEQ) { for (s = d->l; s >= 0; s = c->nd[s].next) jrun(j, c->nd[s].l); return; }
    if (d->op == S_IF) { JV q = jev(j, d->l); int z = jzero(j, q.p[0]), e; jrun(j, d->r); if (d->x >= 0) { e = jj(j, 0); jh(j, z); jrun(j, d->x); jh(j, e); } else jh(j, z); return; }
    if (d->op == S_FOR) { float *n = jt(j, 1); int top, z, f; JV q; jrun(j, d->l); jset(j, n, 0); top = j->n; jm(j, 0x81, 0x3D, n); jd(j, 128); f = jj(j, 3); jm(j, 0xFF, 0x05, n); q = jev(j, d->r); z = jzero(j, q.p[0]); jrun(j, d->x); jev(j, d->next); jback(j, top); jh(j, z); jh(j, f); return; }
    if (d->op == S_RET) { if (d->l >= 0 && d->a < c->nfn && c->fn[d->a].ret >= 0) { JV q = jev(j, d->l); VAR *v = &c->v[c->fn[d->a].ret]; int k; for (k = 0; k < v->cn; k++) jmov(j, c->st + v->at + k, jat(&q, k)); } if (j->nret >= 64) j->bad = 10; else { int at = jj(j, 0); j->ret[j->nret++] = at; } return; }
    if (d->op == S_DISCARD) { jset(j, &x_jdis, 1); if (x_jnend >= 64) j->bad = 10; else { int at = jj(j, 0); x_jend[x_jnend++] = at; } return; }
    jev(j, i);
}
static int x_jit = -1;
static int jit_on(void) { if (x_jit < 0) { char b[4]; x_jit = GetEnvironmentVariableA("GFXEX_JIT", b, 4) == 1 ? b[0] - '0' : 1; } return x_jit; }
static void jit_free(CODE *c) { if (c->jc) VirtualFree(c->jc, 0, MEM_RELEASE); if (c->jd) VirtualFree(c->jd, 0, MEM_RELEASE); c->jc = c->jd = NULL; }
/* the program's own copy of the shader: its variables stay at one place from now on */
static void jit_make(CODE *c, const char *what, unsigned prog)
{
    JIT j; int rt[64], k; if (!jit_on() || c->root < 0) return; ZeroMemory(&j, sizeof j); j.k = c; j.ret = rt; j.cap = 0x20000; j.capt = 0x4000; x_jnend = 0;
    j.c = VirtualAlloc(NULL, j.cap, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); j.t = VirtualAlloc(NULL, 4 * j.capt, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); c->jc = j.c; c->jd = j.t; if (!j.c || !j.t) { jit_free(c); return; }
    jrun(&j, c->root); for (k = 0; k < j.nret; k++) jh(&j, rt[k]); for (k = 0; k < x_jnend; k++) jh(&j, x_jend[k]); jb(&j, 0xC3);
    if (j.bad) { lprintf("gl32: program %u: %s shader not made machine code (reason %d)\r\n", prog, what, j.bad); jit_free(c); return; }
    FlushInstructionCache(GetCurrentProcess(), j.c, j.n); c->jn = j.n;
}
static int x_jbad;
static void crun(CODE *c, EVC *e)                            /* one run of a shader; its inputs are in c->st */
{
    static float a[STORE], b[STORE]; EVC s; int i, k, w = -1;
    if (!c->jc) { run(c, c->root, e); return; }
    if (x_jit == 2) { CopyMemory(a, c->st, 4 * c->nst); s = *e; }
    x_je = e; x_jnc = e->noclamp; x_jdis = 0; ((void (*)(void))c->jc)(); e->discard = x_jdis; if (x_jit != 2) return;
    CopyMemory(b, c->st, 4 * c->nst); CopyMemory(c->st, a, 4 * c->nst); run(c, c->root, &s);      /* the other way, from the same start */
    for (i = 0; i < c->nst; i++) { float d = b[i] - c->st[i], m = c->st[i]; if (d < 0) d = -d; if (m < 0) m = -m; if (!(d <= 1e-4f * (m > 1 ? m : 1)) && *(DWORD *)&b[i] != *(DWORD *)&c->st[i]) { w = i; break; } }
    if (w < 0 && !s.discard != !e->discard) w = 9999;
    for (i = 0; w < 0 && i < 8; i++) { if (s.seen[i] != e->seen[i]) w = 8000 + i; for (k = 0; k < 2; k++) { float d = s.tc[i][k] - e->tc[i][k]; if (d > 1e-3f || d < -1e-3f) w = 7000 + i; } }
    if (w >= 0) { const char *n = "?"; for (i = 0; i < c->nv; i++) if (w >= c->v[i].at && w < c->v[i].at + c->v[i].cn * c->v[i].cnt) n = c->v[i].n; if (x_jbad++ < 40) { char l[200]; wsprintfA(l, "gl32: machine code differs at %d (%s): %d instead of %d /1000\r\n", w, n, w < STORE ? (int)(b[w] * 1000) : 0, w < STORE ? (int)(c->st[w] * 1000) : 0); lputs(l); } }
    s.fwm = e->fwm; *e = s;
}
