/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * tiletest <d3d9 layer dll> <directory with the extracted ps20_*.bin, vs20_*.bin> [out.txt] [short] [triples] - all of
 * Gecko's compositor shaders, 4x4 blocks of different colours read back in the middle of every block:
 * 1. page shaders (RGB, RGBA, component alpha, each with and without a mask) over texture and mask sizes;
 * 2. every kind of draw after every other one in ONE scene, repeated with the same textures, then random triples, some of their draws off-screen: finds
 *    coordinate scales the driver keeps from an earlier non-power-of-two texture (gfxd3d9.c scale_reset);
 * 3. random order with other textures and tile parts (the program's own vertex shaders).
 * "short": only part 2. Run it under an exe name listed in GfxEx\D3D9 "Programs".
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef IDirect3D9 *(WINAPI *T_C9)(UINT);
typedef struct { float x, y, z, rhw, u[4][2], m[2][4]; } VTX;              /* t0..t3 textures, t4 and t5 mask, as the layer's twin */
#define FVF (D3DFVF_XYZRHW | D3DFVF_TEX6 | D3DFVF_TEXCOORDSIZE4(4) | D3DFVF_TEXCOORDSIZE4(5))
static IDirect3DDevice9 *dev;
static DWORD col(int k, int bx, int by)                                    /* k = 0: on black, 1: on white (never darker) */
{
    int r = 20 + bx * 45, g = 15 + by * 50, b = 10 + ((bx * 5 + by * 3) % 7) * 25, a = 40 + ((bx + by * 2) % 5) * 45;
    if (k) { r += 60; g += 40; b += 20; }
    return ((DWORD)a << 24) | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
}
static int mval(int bx, int by) { return ((bx * 3 + by * 5) % 4) * 85; }
static int yv(int p, int bx, int by);
static IDirect3DTexture9 *mk(UINT w, UINT h, int kind)
{
    IDirect3DTexture9 *t = NULL, *s = NULL; D3DLOCKED_RECT l; UINT x, y; IDirect3DSurface9 *a, *b; D3DFORMAT f = kind >= 2 ? D3DFMT_A8 : D3DFMT_A8R8G8B8;
    if (FAILED(IDirect3DDevice9_CreateTexture(dev, w, h, 1, 0, f, D3DPOOL_DEFAULT, &t, NULL)) || FAILED(IDirect3DDevice9_CreateTexture(dev, w, h, 1, 0, f, D3DPOOL_SYSTEMMEM, &s, NULL))) return NULL;
    IDirect3DTexture9_LockRect(s, 0, &l, NULL, 0);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) { BYTE *p = (BYTE *)l.pBits + y * l.Pitch; int bx = x * 4 / w, by = y * 4 / h; if (kind >= 2) p[x] = (BYTE)(kind == 2 ? mval(bx, by) : yv(kind - 3, bx, by)); else ((DWORD *)p)[x] = col(kind, bx, by); }
    IDirect3DTexture9_UnlockRect(s, 0);
    IDirect3DTexture9_GetSurfaceLevel(s, 0, &a); IDirect3DTexture9_GetSurfaceLevel(t, 0, &b); IDirect3DDevice9_UpdateSurface(dev, a, NULL, b, NULL);
    IDirect3DSurface9_Release(a); IDirect3DSurface9_Release(b); IDirect3DTexture9_Release(s); return t;
}

/* ---- random order: every kind of draw after every other, textures left bound as Gecko leaves them ---- */
#define NT 6
static const UINT TZ[NT][2] = { { 512, 512 }, { 413, 149 }, { 256, 128 }, { 1400, 1021 }, { 68, 27 }, { 119, 50 } }, MZ[NT][2] = { { 400, 315 }, { 920, 570 }, { 256, 256 }, { 119, 50 }, { 1240, 698 }, { 33, 41 } }, YZ[4][2] = { { 256, 144 }, { 640, 360 }, { 854, 480 }, { 1280, 720 } };
static const float M6[3][4] = { { 1.164f, 0, 1.596f, 0 }, { 1.164f, -.391f, -.813f, 0 }, { 1.164f, 2.017f, 0, 0 } };
static int yv(int p, int bx, int by) { return p == 0 ? 60 + ((bx * 3 + by * 5) % 8) * 20 : p == 1 ? 90 + ((bx + by * 3) % 5) * 18 : 95 + ((bx * 2 + by) % 5) * 16; }
static DWORD rnd(void) { static DWORD r = 12345; r = r * 1664525u + 1013904223u; return r >> 10; }
typedef struct { int s, a, m; } CFG;
static int seq(FILE *o, IDirect3DPixelShader9 **ps, IDirect3DSurface9 *rts, IDirect3DSurface9 *sys, int n, IDirect3DVertexShader9 *v0, IDirect3DVertexShader9 *v1)
{
    static IDirect3DTexture9 *ct[NT][2], *mt[NT], *yt[4][3]; int from[12][12], runs[12][12]; static const char *N[12] = { "RGB", "RGBA", "C1", "C2", "RGBm", "RGBAm", "C1m", "C2m", "YUV", "YUVm", "SOL", "SOLm" };
    int i, k, j, bx, by, fails = 0; CFG c, p = { 0, 0, 0 }; static const float one[4] = { 1, 0, 0, 0 }, sol[4] = { .8f, .6f, .4f, 1 };
    memset(from, 0, sizeof from); memset(runs, 0, sizeof runs);
    if (!mt[0]) for (i = 0; i < NT; i++) { ct[i][0] = mk(TZ[i][0], TZ[i][1], 0); ct[i][1] = mk(TZ[i][0], TZ[i][1], 1); mt[i] = mk(MZ[i][0], MZ[i][1], 2); }
    for (i = 0; i < 4 && !yt[3][2]; i++) for (k = 0; k < 3; k++) yt[i][k] = mk(YZ[i][0] >> !!k, YZ[i][1] >> !!k, 3 + k);
    for (i = 0; i < n; i++) {
        int ix = 0, iy = 0, nx = 4, ny = 4; VTX q[4]; D3DLOCKED_RECT l; int bad = 0, mask, tn = 0; DWORD fp = 0; int e0 = 0; IDirect3DTexture9 *t[4];
        c.s = rnd() % 12; c.a = rnd() % (c.s == 8 || c.s == 9 ? 4 : NT); c.m = rnd() % NT; mask = (c.s >= 4 && c.s < 8) || c.s == 9 || c.s == 11;
        if (c.s < 8) { t[tn++] = ct[c.a][0]; if ((c.s & 3) >= 2) t[tn++] = ct[c.a][1]; } else if (c.s < 10) for (k = 0; k < 3; k++) t[tn++] = yt[c.a][k];
        if (mask) { if (c.s == 9 && !((MZ[c.m][0] & (MZ[c.m][0] - 1)) || (MZ[c.m][1] & (MZ[c.m][1] - 1)))) c.m = 0; t[tn++] = mt[c.m]; }
        for (k = 0; k < tn; k++) IDirect3DDevice9_SetTexture(dev, k, (IDirect3DBaseTexture9 *)t[k]);
        memset(q, 0, sizeof q); for (k = 0; k < 4; k++) { float X = (float)(k & 1), Y = (float)(k >> 1); q[k].x = X * 256 - .5f; q[k].y = Y * 256 - .5f; q[k].rhw = 1; for (j = 0; j < 4; j++) { q[k].u[j][0] = X; q[k].u[j][1] = Y; } for (j = 0; j < 2; j++) { q[k].m[j][0] = X; q[k].m[j][1] = Y; q[k].m[j][2] = q[k].m[j][3] = 1; } }
        IDirect3DDevice9_SetPixelShader(dev, ps[c.s]); IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c.s >= 10 ? sol : one, 1); if (c.s == 8 || c.s == 9) IDirect3DDevice9_SetPixelShaderConstantF(dev, 1, &M6[0][0], 3);
        IDirect3DDevice9_BeginScene(dev);
        if (v0) {       /* the program's own vertex shaders: unit quad, c0..3 layer, c4..7 projection, c8 target offset, c9 texture rectangle, c10 quad, c11 mask rectangle */
            static const float uq[4][4] = { { 0, 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 1, 1, 0, 1 } }; float C[12][4]; memset(C, 0, sizeof C);
            nx = 1 << rnd() % 3; ny = 1 << rnd() % 3; if (c.s < 8 && TZ[c.a][0] < 100) nx = ny = 4;    /* too small to take parts of */ ix = rnd() % (5 - nx); iy = rnd() % (5 - ny);
            for (k = 0; k < 4; k++) C[k][k] = 1;
            C[4][0] = 2.f / 256; C[5][1] = -2.f / 256; C[6][2] = 1; C[7][0] = -1; C[7][1] = 1; C[7][3] = 1;
            C[9][0] = ix / 4.f; C[9][1] = iy / 4.f; C[9][2] = nx / 4.f; C[9][3] = ny / 4.f; C[10][2] = C[10][3] = C[11][2] = C[11][3] = 256;
            IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, &C[0][0], 12); IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZW); IDirect3DDevice9_SetVertexShader(dev, mask ? v1 : v0);
            IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, uq, 16);
        } else IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX));
        IDirect3DDevice9_EndScene(dev); IDirect3DDevice9_GetRenderTargetData(dev, rts, sys);
        if (FAILED(IDirect3DSurface9_LockRect(sys, &l, NULL, D3DLOCK_READONLY))) return 999;
        for (by = 0; by < 4; by++) for (bx = 0; bx < 4; bx++) { DWORD px = ((DWORD *)((BYTE *)l.pBits + (32 + by * 64) * l.Pitch))[32 + bx * 64]; int sx = (int)(ix + (bx + .5f) * nx / 4), sy = (int)(iy + (by + .5f) * ny / 4), ok = 1; DWORD a = col(0, sx, sy), b = col(1, sx, sy);
            for (k = 1; k < 4; k++) { int sh = 24 - 8 * k, g = (px >> sh) & 255, e;
                if (c.s < 8) e = (c.s & 3) == 2 ? (int)((a >> sh) & 255) - (int)((b >> sh) & 255) + 255 : (int)((a >> sh) & 255);
                else if (c.s < 10) e = (int)(255 * (M6[k - 1][0] * (yv(0, sx, sy) / 255.f - .06275f) + M6[k - 1][1] * (yv(1, sx, sy) / 255.f - .50196f) + M6[k - 1][2] * (yv(2, sx, sy) / 255.f - .50196f)));
                else e = k == 1 ? 204 : k == 2 ? 153 : 102;
                if (e < 0) e = 0;
                if (e > 255 && !(c.s == 9)) e = 255;               /* like the original: video is not clamped before the mask */
                if (mask) e = e * mval(bx, by) / 255;
                if (e > 255) e = 255;
                if (abs(e - g) > 12) { ok = 0; e0 = e; } }
            if (!ok && !bad++) fp = px; }
        IDirect3DSurface9_UnlockRect(sys); runs[p.s][c.s]++;
        if (bad) { from[p.s][c.s]++; if (fails++ < 14) fprintf(o, "  #%d %s(tex %d mask %d) after %s(tex %d mask %d): %d of 16 wrong, first %06lx (e %d)\n", i, N[c.s], c.a, c.m, N[p.s], p.a, p.m, bad, fp & 0xFFFFFF, e0); fflush(o); }
        p = c;
    }
    fprintf(o, "%s random order, %s: %d of %d draws wrong\n", fails ? "FAIL" : "PASS", v0 ? "own vertex shaders" : "ready vertices", fails, n);
    for (k = 0; k < 12 && fails; k++) { int f = 0, r = 0; for (j = 0; j < 12; j++) { f += from[j][k]; r += runs[j][k]; } if (f) { fprintf(o, "  %-5s wrong %d of %d; after:", N[k], f, r); for (j = 0; j < 12; j++) if (from[j][k]) fprintf(o, " %s %d/%d", N[j], from[j][k], runs[j][k]); fprintf(o, "\n"); } }
    fflush(o); return fails;
}

/* ---- every kind of draw after every other one, each pair repeated with the SAME textures (a driver may skip work for a
 * texture it has seen on that stage before); third: another draw before the pair ---- */
#define NC 26
typedef struct { int s, a, m; } PC;
static int cyc(FILE *o, IDirect3DPixelShader9 **ps, IDirect3DSurface9 *rts, IDirect3DSurface9 *sys, IDirect3DVertexShader9 *v0, IDirect3DVertexShader9 *v1, int triples)
{
    static const char *N[12] = { "RGB", "RGBA", "C1", "C2", "RGBm", "RGBAm", "C1m", "C2m", "YUV", "YUVm", "SOL", "SOLm" }; static IDirect3DTexture9 *ct[NC][2], *mt[NC], *yt[NC][3]; static PC cf[NC];
    static const UINT YS[2][2] = { { 256, 128 }, { 854, 480 } }, CS[2][2] = { { 512, 512 }, { 413, 149 } }, MS2[2][2] = { { 256, 256 }, { 920, 570 } }; int n = 0, i, j, k, z, t, bx, by, fails = 0, total = 0; static int bycur[NC], byprev[NC]; HRESULT h;
    for (i = 0; i < 12; i++) for (j = 0; j < 2; j++) { int mask = (i >= 4 && i < 8) || i == 9 || i == 11; if (i == 10 && j) continue; if ((i == 9) && !j) continue; cf[n].s = i; cf[n].a = j; cf[n].m = mask ? j : 0;
        if (i < 8) { ct[n][0] = mk(CS[j][0], CS[j][1], 0); if ((i & 3) >= 2) ct[n][1] = mk(CS[j][0], CS[j][1], 1); } else if (i < 10) for (k = 0; k < 3; k++) yt[n][k] = mk(YS[j][0] >> !!k, YS[j][1] >> !!k, 3 + k);
        if (mask) mt[n] = mk(MS2[j][0], MS2[j][1], 2); n++; }
    for (i = 4; i < 8; i++) { cf[n].s = i; cf[n].a = 0; cf[n].m = 1; ct[n][0] = mk(512, 512, 0); if ((i & 3) >= 2) ct[n][1] = mk(512, 512, 1); mt[n] = mk(920, 570, 2); n++; }          /* tile with a mask of another kind of size */
    for (z = 0; z < (triples ? triples : n * n); z++) {
        int q[3], cnt = 0, rep, bad = 0; if (triples) { q[cnt++] = rnd() % n; q[cnt++] = rnd() % n; q[cnt++] = rnd() % n; } else { q[cnt++] = z / n; q[cnt++] = z % n; }
        for (rep = 0; rep < 3 && !bad; rep++) for (t = 0; t < cnt; t++) {
            int c = q[t], s = cf[c].s, mask = mt[c] != NULL, tn = 0; IDirect3DTexture9 *tx[4]; D3DLOCKED_RECT l; float C[12][4]; static const float uq[4][4] = { { 0, 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 1, 1, 0, 1 } }, one[4] = { 1, 0, 0, 0 }, sol[4] = { .8f, .6f, .4f, 1 };
            if (s < 8) { tx[tn++] = ct[c][0]; if ((s & 3) >= 2) tx[tn++] = ct[c][1]; } else if (s < 10) for (k = 0; k < 3; k++) tx[tn++] = yt[c][k];
            if (mask) tx[tn++] = mt[c];
            for (k = 0; k < tn; k++) IDirect3DDevice9_SetTexture(dev, k, (IDirect3DBaseTexture9 *)tx[k]);
            memset(C, 0, sizeof C); for (k = 0; k < 4; k++) C[k][k] = 1;
            C[4][0] = 2.f / 256; C[5][1] = -2.f / 256; C[6][2] = 1; C[7][0] = -1; C[7][1] = 1; C[7][3] = 1; C[9][2] = C[9][3] = 1; C[10][2] = C[10][3] = C[11][2] = C[11][3] = 256;
            if (triples && t != cnt - 1 && !(rnd() % 3)) C[10][0] = 1000;      /* off the target: the runtime may drop it */
            IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, &C[0][0], 12); IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZW); IDirect3DDevice9_SetVertexShader(dev, mask ? v1 : v0); IDirect3DDevice9_SetPixelShader(dev, ps[s]); IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, s >= 10 ? sol : one, 1); if (s == 8 || s == 9) IDirect3DDevice9_SetPixelShaderConstantF(dev, 1, &M6[0][0], 3);
            if (!t) IDirect3DDevice9_BeginScene(dev);
            h = IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, uq, 16); (void)h;
            if (t != cnt - 1) continue;
            IDirect3DDevice9_EndScene(dev);
            IDirect3DDevice9_GetRenderTargetData(dev, rts, sys); if (FAILED(IDirect3DSurface9_LockRect(sys, &l, NULL, D3DLOCK_READONLY))) return 999;
            for (by = 0; by < 4; by++) for (bx = 0; bx < 4; bx++) { DWORD px = ((DWORD *)((BYTE *)l.pBits + (32 + by * 64) * l.Pitch))[32 + bx * 64], a = col(0, bx, by), b = col(1, bx, by); int ok = 1;
                for (k = 1; k < 4; k++) { int sh = 24 - 8 * k, g = (px >> sh) & 255, e;
                    if (s < 8) e = (s & 3) == 2 ? (int)((a >> sh) & 255) - (int)((b >> sh) & 255) + 255 : (int)((a >> sh) & 255);
                    else if (s < 10) e = (int)(255 * (M6[k - 1][0] * (yv(0, bx, by) / 255.f - .06275f) + M6[k - 1][1] * (yv(1, bx, by) / 255.f - .50196f) + M6[k - 1][2] * (yv(2, bx, by) / 255.f - .50196f)));
                    else e = k == 1 ? 204 : k == 2 ? 153 : 102;
                    e = e < 0 ? 0 : e > 255 ? 255 : e; if (mask) e = e * mval(bx, by) / 255; if (abs(e - g) > 14) ok = 0; }
                if (!ok) bad++; }
            IDirect3DSurface9_UnlockRect(sys);
        }
        total++; if (bad && !triples && fails < 60) fprintf(o, "%s %s%s%s>%s%s%s", fails % 6 ? "" : "\n ", N[cf[q[0]].s], cf[q[0]].a ? "n" : "p", mt[q[0]] ? cf[q[0]].m ? "Mn" : "Mp" : "", N[cf[q[1]].s], cf[q[1]].a ? "n" : "p", mt[q[1]] ? cf[q[1]].m ? "Mn" : "Mp" : "");
        if (bad) { fails++; bycur[q[cnt - 1]]++; byprev[q[cnt - 2]]++; }
    }
    if (!triples && fails) fprintf(o, "\n");
    fprintf(o, "%s %s, same textures again: %d of %d wrong\n", fails ? "FAIL" : "PASS", triples ? "random triples" : "all pairs", fails, total);
    if (fails) { fprintf(o, "   wrong draw:"); for (i = 0; i < n; i++) if (bycur[i]) fprintf(o, " %s%s%s:%d", N[cf[i].s], cf[i].a ? "/npot" : "/pot", mt[i] ? cf[i].m ? "+Mnpot" : "+Mpot" : "", bycur[i]); fprintf(o, "\n   draw before:"); for (i = 0; i < n; i++) if (byprev[i]) fprintf(o, " %s%s%s:%d", N[cf[i].s], cf[i].a ? "/npot" : "/pot", mt[i] ? cf[i].m ? "+Mnpot" : "+Mpot" : "", byprev[i]); fprintf(o, "\n"); }
    memset(bycur, 0, sizeof bycur); memset(byprev, 0, sizeof byprev); fflush(o);
    for (i = 0; i < n; i++) { for (k = 0; k < 2; k++) if (ct[i][k]) { IDirect3DTexture9_Release(ct[i][k]); ct[i][k] = NULL; } if (mt[i]) { IDirect3DTexture9_Release(mt[i]); mt[i] = NULL; } for (k = 0; k < 3; k++) if (yt[i][k]) { IDirect3DTexture9_Release(yt[i][k]); yt[i][k] = NULL; } }
    for (k = 0; k < 4; k++) IDirect3DDevice9_SetTexture(dev, k, NULL);
    return fails;
}
int main(int argc, char **argv)
{
    static const struct { const char *n, *f; int kind, mask; } SH[] = { { "RGB", "ps20_03a3cce4.bin", 0, 0 }, { "RGBA", "ps20_03a3ce04.bin", 1, 0 }, { "Comp1", "ps20_03a3cf00.bin", 2, 0 }, { "Comp2", "ps20_03a3d08c.bin", 3, 0 }, { "RGB+mask", "ps20_03a3d7d4.bin", 0, 1 }, { "RGBA+mask", "ps20_03a3d974.bin", 1, 1 }, { "Comp1+mask", "ps20_03a3daf0.bin", 2, 1 }, { "Comp2+mask", "ps20_03a3dcfc.bin", 3, 1 } };
    static const UINT TS[][2] = { { 512, 512 }, { 413, 149 }, { 256, 128 }, { 1400, 1021 } }, MS[][2] = { { 400, 315 }, { 920, 570 }, { 256, 256 }, { 119, 50 } };
    FILE *o = fopen(argc > 3 ? argv[3] : "tiletest.txt", "w"); HMODULE m; IDirect3D9 *d3; D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr; int s, ts, ms, k, j, fails = 0;
    IDirect3DTexture9 *rt; IDirect3DSurface9 *rts, *sys; static const float c0[4] = { 1, 0, 0, 0 };
    if (!o || argc < 3 || !(m = LoadLibraryA(argv[1])) || !(d3 = ((T_C9)(void *)GetProcAddress(m, "Direct3DCreate9"))(D3D_SDK_VERSION))) return 2;
    w = CreateWindowA("STATIC", "tiletest", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL); memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.hDeviceWindow = w; pp.BackBufferWidth = pp.BackBufferHeight = 64;
    if (FAILED(hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "CreateDevice %08lx\n", hr); return 3; }
    IDirect3DDevice9_CreateTexture(dev, 256, 256, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL); IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rts); IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 256, 256, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
    IDirect3DDevice9_SetRenderTarget(dev, 0, rts); IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE); IDirect3DDevice9_SetFVF(dev, FVF);
    for (k = 0; k < 4; k++) { IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR); }
    for (s = argc > 4 ? 8 : 0; s < 8; s++) {
        static DWORD code[1024]; char p[MAX_PATH]; FILE *f; IDirect3DPixelShader9 *ps = NULL; wsprintfA(p, "%s\\%s", argv[2], SH[s].f);
        if (!(f = fopen(p, "rb"))) { fprintf(o, "no %s\n", p); fails++; continue; }
        fread(code, 1, sizeof code, f); fclose(f); if (FAILED(hr = IDirect3DDevice9_CreatePixelShader(dev, code, &ps))) { fprintf(o, "%s: CreatePixelShader %08lx\n", SH[s].n, hr); fails++; continue; }
        for (ts = 0; ts < 4; ts++) for (ms = 0; ms < (SH[s].mask ? 4 : 1); ms++) {
            IDirect3DTexture9 *t[3]; int n = SH[s].kind >= 2 ? 2 : 1, bad = 0, bx, by; VTX q[4]; D3DLOCKED_RECT l; char got[128] = "";
            for (k = 0; k < n; k++) t[k] = mk(TS[ts][0], TS[ts][1], k);
            if (SH[s].mask) t[n++] = mk(MS[ms][0], MS[ms][1], 2);
            for (k = 0; k < 4; k++) IDirect3DDevice9_SetTexture(dev, k, k < n ? (IDirect3DBaseTexture9 *)t[k] : NULL);
            memset(q, 0, sizeof q); for (k = 0; k < 4; k++) { float X = (float)(k & 1), Y = (float)(k >> 1); q[k].x = X * 256 - .5f; q[k].y = Y * 256 - .5f; q[k].rhw = 1; for (j = 0; j < 4; j++) { q[k].u[j][0] = X; q[k].u[j][1] = Y; } for (j = 0; j < 2; j++) { q[k].m[j][0] = X; q[k].m[j][1] = Y; q[k].m[j][2] = q[k].m[j][3] = 1; } }
            IDirect3DDevice9_SetPixelShader(dev, ps); IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c0, 1); IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0x55FF00FF, 1, 0);
            IDirect3DDevice9_BeginScene(dev); hr = IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev); IDirect3DDevice9_GetRenderTargetData(dev, rts, sys);
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &l, NULL, D3DLOCK_READONLY))) {
                for (by = 0; by < 4; by++) for (bx = 0; bx < 4; bx++) {
                    DWORD px = ((DWORD *)((BYTE *)l.pBits + (32 + by * 64) * l.Pitch))[32 + bx * 64], a = col(0, bx, by), b = col(1, bx, by); int e[4], g[4], ok = 1;
                    for (k = 0; k < 4; k++) { int sh = 24 - 8 * k, x = (a >> sh) & 255, y = (b >> sh) & 255; g[k] = (px >> sh) & 255; e[k] = SH[s].kind == 2 ? x - y + 255 : x; if (SH[s].kind == 0 && !k) e[k] = 255; }
                    if (SH[s].kind >= 2) e[0] = (int)((a >> 8) & 255) - (int)((b >> 8) & 255) + 255;
                    for (k = 0; k < 4; k++) { if (e[k] > 255) e[k] = 255; if (SH[s].mask) e[k] = e[k] * mval(bx, by) / 255; if (abs(e[k] - g[k]) > 9) ok = 0; }
                    if (!ok && ++bad <= 3) sprintf(got + strlen(got), " (%d,%d) %08lx want %02x%02x%02x%02x", bx, by, px, e[0], e[1], e[2], e[3]);
                }
                IDirect3DSurface9_UnlockRect(sys);
            } else bad = 99;
            fprintf(o, "%s %-10s tex %4ux%-4u", bad ? "FAIL" : "PASS", SH[s].n, TS[ts][0], TS[ts][1]); if (SH[s].mask) fprintf(o, " mask %3ux%-3u", MS[ms][0], MS[ms][1]);
            if (bad) fprintf(o, " %d of 16 wrong%s", bad, got); fprintf(o, "\n"); fflush(o); fails += bad != 0;
            for (k = 0; k < n; k++) { IDirect3DDevice9_SetTexture(dev, k, NULL); if (t[k]) IDirect3DTexture9_Release(t[k]); }
        }
        IDirect3DDevice9_SetPixelShader(dev, NULL); IDirect3DPixelShader9_Release(ps);
    }
    {   static const char *F[12] = { "ps20_03a3cce4.bin", "ps20_03a3ce04.bin", "ps20_03a3cf00.bin", "ps20_03a3d08c.bin", "ps20_03a3d7d4.bin", "ps20_03a3d974.bin", "ps20_03a3daf0.bin", "ps20_03a3dcfc.bin", "ps20_03a3d20c.bin", "ps20_03a3defc.bin", "ps20_03a3d454.bin", "ps20_03a3e1c4.bin" };
        IDirect3DPixelShader9 *all[12]; static DWORD code[1024]; char p[MAX_PATH]; FILE *f; int okk = 1;
        for (k = 0; k < 12; k++) { all[k] = NULL; wsprintfA(p, "%s\\%s", argv[2], F[k]); if ((f = fopen(p, "rb"))) { fread(code, 1, sizeof code, f); fclose(f); IDirect3DDevice9_CreatePixelShader(dev, code, &all[k]); } if (!all[k]) okk = 0; }
        if (okk) { IDirect3DVertexShader9 *vv[2] = { NULL, NULL }; static const char *VF[2] = { "vs20_03a3ca74.bin", "vs20_03a3d4ec.bin" };
            if (argc <= 4) fails += seq(o, all, rts, sys, 1500, NULL, NULL);
            for (k = 0; k < 2; k++) { wsprintfA(p, "%s\\%s", argv[2], VF[k]); if ((f = fopen(p, "rb"))) { fread(code, 1, sizeof code, f); fclose(f); IDirect3DDevice9_CreateVertexShader(dev, code, &vv[k]); } }
            if (vv[0] && vv[1]) { fails += cyc(o, all, rts, sys, vv[0], vv[1], 0); fails += cyc(o, all, rts, sys, vv[0], vv[1], argc > 5 ? atoi(argv[5]) : 1200); }
            if (argc > 4) { fprintf(o, "done, %d failed\n", fails); fclose(o); return fails; }
            if (vv[0] && vv[1]) fails += seq(o, all, rts, sys, 3000, vv[0], vv[1]); else { fails++; fprintf(o, "vertex shader missing\n"); }
        } else { fails++; fprintf(o, "shader missing\n"); } }
    fprintf(o, "done, %d failed\n", fails); fclose(o); return fails;
}
