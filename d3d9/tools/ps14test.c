/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * ps14test <gfxd3d9.dll> <shader dir> [out.txt] - hardware check of the layer's ps_1_4 versions of Gecko's Direct3D 9
 * compositor pixel shaders. For each original ps_2_0 shader (<shader dir>\ps20_<offset>.bin, extracted from the
 * program with extract_shaders.py), it creates the shader THROUGH THE LAYER (which substitutes its ps_1_4 version),
 * binds known textures and constants, draws a quad into a 16x16 A8R8G8B8 render target, reads one pixel back and
 * compares it with the original's maths computed here. The mask test only passes if the projective divide works:
 * the mask's right texel (alpha 0.75) is reached only after dividing t1 by its z.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <math.h>

typedef IDirect3D9 *(WINAPI *T_C9)(UINT);
typedef struct { float x, y, z, rhw, u0, v0, u1, v1, u2, v2, u3, v3, u4, v4, z4, w4, u5, v5, z5, w5; } VTX;   /* t0..t3: textures, t4 and t5: mask (as the layer remaps, z also in w) */
#define FVF (D3DFVF_XYZRHW | D3DFVF_TEX6 | D3DFVF_TEXCOORDSIZE2(0) | D3DFVF_TEXCOORDSIZE2(1) | D3DFVF_TEXCOORDSIZE2(2) | D3DFVF_TEXCOORDSIZE2(3) | D3DFVF_TEXCOORDSIZE4(4) | D3DFVF_TEXCOORDSIZE4(5))

enum { RGB, RGBA, COMP1, COMP2, YCBCR, SOLID };
typedef struct { const char *file, *name; int kind, mask; } CASE;
static const CASE CASES[] = {
    { "ps20_03a3cce4.bin", "RGB", RGB, 0 },          { "ps20_03a3ce04.bin", "RGBA", RGBA, 0 },
    { "ps20_03a3cf00.bin", "ComponentPass1", COMP1, 0 }, { "ps20_03a3d08c.bin", "ComponentPass2", COMP2, 0 },
    { "ps20_03a3d20c.bin", "YCbCr", YCBCR, 0 },      { "ps20_03a3d454.bin", "SolidColor", SOLID, 0 },
    { "ps20_03a3d7d4.bin", "RGB+mask", RGB, 1 },     { "ps20_03a3d974.bin", "RGBA+mask", RGBA, 1 },
    { "ps20_03a3daf0.bin", "ComponentPass1+mask", COMP1, 1 }, { "ps20_03a3dcfc.bin", "ComponentPass2+mask", COMP2, 1 },
    { "ps20_03a3defc.bin", "YCbCr+mask", YCBCR, 1 }, { "ps20_03a3e1c4.bin", "SolidColor+mask", SOLID, 1 },
};
/* inputs */
static const float T0[4] = { 0.8f, 0.4f, 0.2f, 0.6f };      /* s2D (black for component alpha) */
static const float T1[4] = { 0.9f, 0.7f, 0.5f, 0.95f };     /* s2DWhite */
static const float OP = 0.75f, MASK_R = 0.75f, MASK_L = 0.25f;
static const float SOLIDC[4] = { 0.2f, 0.4f, 0.6f, 0.8f };
static const float YV = 0.5f, CBV = 0.4f, CRV = 0.6f;
static const float M601[3][4] = { { 1.164f, 0.0f, 1.596f, 0 }, { 1.164f, -0.392f, -0.813f, 0 }, { 1.164f, 2.017f, 0.0f, 0 } };

static float clamp1(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static void expect(const CASE *c, float o[4])        /* the original ps_2_0 shader's result */
{
    int i;
    switch (c->kind) {
    case RGB:   for (i = 0; i < 3; i++) o[i] = T0[i] * OP; o[3] = OP; break;
    case RGBA:  for (i = 0; i < 4; i++) o[i] = T0[i] * OP; break;
    case COMP1: for (i = 0; i < 3; i++) o[i] = (T0[i] - T1[i] + 1) * OP; break;
    case COMP2: for (i = 0; i < 3; i++) o[i] = T0[i] * OP; o[3] = (T0[1] - T1[1] + 1) * OP; break;
    case YCBCR: {
        float v[3] = { YV - 0.0627499968f, CBV - 0.50195998f, CRV - 0.50195998f };
        for (i = 0; i < 3; i++) o[i] = (M601[i][0] * v[0] + M601[i][1] * v[1] + M601[i][2] * v[2]) * OP;
        o[3] = OP; break; }
    case SOLID: for (i = 0; i < 4; i++) o[i] = SOLIDC[i]; break;
    }
    if (c->mask) for (i = 0; i < (c->kind == COMP1 ? 3 : 4); i++) o[i] *= MASK_R;
    if (c->kind == COMP1) o[3] = o[1];                  /* alpha = the final green */
    for (i = 0; i < 4; i++) o[i] = clamp1(o[i]);
}

static IDirect3DTexture9 *tex(IDirect3DDevice9 *d, D3DFORMAT f, const float l[4], const float r[4])
{
    IDirect3DTexture9 *t = NULL; D3DLOCKED_RECT lr; IDirect3DTexture9 *s = NULL;
    if (FAILED(IDirect3DDevice9_CreateTexture(d, 2, 1, 1, 0, f, D3DPOOL_MANAGED, &t, NULL))) return NULL;
    if (SUCCEEDED(IDirect3DTexture9_LockRect(t, 0, &lr, NULL, 0))) {
        if (f == D3DFMT_A8R8G8B8) {
            DWORD *p = (DWORD *)lr.pBits; int k;
            for (k = 0; k < 2; k++) { const float *c = k ? r : l;
                p[k] = ((DWORD)(c[3] * 255 + .5f) << 24) | ((DWORD)(c[0] * 255 + .5f) << 16) | ((DWORD)(c[1] * 255 + .5f) << 8) | (DWORD)(c[2] * 255 + .5f); }
        } else { BYTE *p = (BYTE *)lr.pBits; p[0] = (BYTE)(l[3] * 255 + .5f); p[1] = (BYTE)(r[3] * 255 + .5f); }   /* A8/L8: one byte */
        IDirect3DTexture9_UnlockRect(t, 0);
    }
    (void)s; return t;
}

int main(int argc, char **argv)
{
    FILE *o = fopen(argc > 3 ? argv[3] : "ps14test.txt", "w"); HMODULE m; T_C9 c9; IDirect3D9 *d3; IDirect3DDevice9 *dev = NULL;
    D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr; int i, pass = 0, fail = 0; D3DFORMAT planefmt = D3DFMT_A8;
    IDirect3DTexture9 *rt = NULL; IDirect3DSurface9 *rts = NULL, *sys = NULL;
    IDirect3DTexture9 *t0, *t1, *tm, *tm8, *ty, *tcb, *tcr;
    if (!o || argc < 3) return 2;
    if (!(m = LoadLibraryA(argv[1])) || !(c9 = (T_C9)(void *)GetProcAddress(m, "Direct3DCreate9"))) { fprintf(o, "cannot load %s\n", argv[1]); return 3; }
    if (!(d3 = c9(D3D_SDK_VERSION))) { fprintf(o, "Direct3DCreate9 failed\n"); return 4; }
    {   static const struct { D3DFORMAT f; const char *n; } F[] = { { D3DFMT_A8, "A8" }, { D3DFMT_L8, "L8" }, { D3DFMT_A8L8, "A8L8" }, { D3DFMT_A8R8G8B8, "A8R8G8B8" } };
        D3DDISPLAYMODE dm; IDirect3D9_GetAdapterDisplayMode(d3, 0, &dm);
        for (i = 0; i < 4; i++) fprintf(o, "texture format %-8s: %s\n", F[i].n,
            SUCCEEDED(IDirect3D9_CheckDeviceFormat(d3, 0, D3DDEVTYPE_HAL, dm.Format, 0, D3DRTYPE_TEXTURE, F[i].f)) ? "yes" : "NO");
        if (FAILED(IDirect3D9_CheckDeviceFormat(d3, 0, D3DDEVTYPE_HAL, dm.Format, 0, D3DRTYPE_TEXTURE, D3DFMT_A8))) planefmt = (D3DFORMAT)0;
    }
    w = CreateWindowA("STATIC", "ps14test", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.BackBufferWidth = 64; pp.BackBufferHeight = 64; pp.hDeviceWindow = w;
    hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev);
    fprintf(o, "CreateDevice hr %08lx\n", hr);
    if (FAILED(hr)) return 5;
    hr = IDirect3DDevice9_CreateTexture(dev, 16, 16, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL);
    if (FAILED(hr)) { fprintf(o, "render target hr %08lx\n", hr); return 6; }
    IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rts);
    IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 16, 16, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
    {   static const float Z[4] = { 0, 0, 0, 0 }; float ml[4] = { 0.1f, 0.1f, 0.1f, MASK_L }, mr[4] = { 0.9f, 0.9f, 0.9f, MASK_R };
        float y[4] = { 0, 0, 0, YV }, cb[4] = { 0, 0, 0, CBV }, cr[4] = { 0, 0, 0, CRV }; (void)Z;
        t0 = tex(dev, D3DFMT_A8R8G8B8, T0, T0); t1 = tex(dev, D3DFMT_A8R8G8B8, T1, T1); tm = tex(dev, D3DFMT_A8R8G8B8, ml, mr);
        tm8 = tex(dev, D3DFMT_A8, ml, mr);          /* through the layer: an L8 stand-in on cards without A8 */
        fprintf(o, "A8 mask texture: %s\n", tm8 ? "created" : "FAILED");
        ty = planefmt ? tex(dev, planefmt, y, y) : NULL; tcb = planefmt ? tex(dev, planefmt, cb, cb) : NULL; tcr = planefmt ? tex(dev, planefmt, cr, cr) : NULL;
    }
    for (i = 0; i < 4; i++) {
        IDirect3DDevice9_SetSamplerState(dev, i, D3DSAMP_MINFILTER, D3DTEXF_POINT); IDirect3DDevice9_SetSamplerState(dev, i, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        IDirect3DDevice9_SetSamplerState(dev, i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice9_SetFVF(dev, FVF);
    for (i = 0; i < 2 * (int)(sizeof(CASES) / sizeof(CASES[0])); i++) {
        const CASE *c = &CASES[i % (int)(sizeof(CASES) / sizeof(CASES[0]))]; int a8mask = i >= (int)(sizeof(CASES) / sizeof(CASES[0]));
        char label[48]; char p[MAX_PATH]; FILE *f; static DWORD code[4096]; long sz; IDirect3DPixelShader9 *ps = NULL;
        float e[4], got[4]; int k, ok = 1, ms;
#define TC 0.25f, 0.5f, 0.25f, 0.5f, 0.25f, 0.5f, 0.25f, 0.5f, 0.375f, 0.25f, 0.5f, 0.5f, 0.375f, 0.25f, 0.5f, 0.5f
        VTX v[4] = { { -0.5f, -0.5f, 0, 1, TC }, { 15.5f, -0.5f, 0, 1, TC }, { -0.5f, 15.5f, 0, 1, TC }, { 15.5f, 15.5f, 0, 1, TC } };
        if (a8mask && !c->mask) continue;          /* second round: only the mask shaders, with an A8 mask */
        wsprintfA(label, "%s%s", c->name, a8mask ? " (A8)" : "");
        wsprintfA(p, "%s\\%s", argv[2], c->file);
        if (!(f = fopen(p, "rb"))) { fprintf(o, "%-26s cannot read %s\n", label, p); fail++; continue; }
        sz = (long)fread(code, 1, sizeof code, f); fclose(f); (void)sz;
        hr = IDirect3DDevice9_CreatePixelShader(dev, code, &ps);
        if (FAILED(hr)) { fprintf(o, "%-26s FAIL CreatePixelShader hr %08lx\n", label, hr); fail++; continue; }
        if (c->kind == YCBCR && !planefmt) { fprintf(o, "%-26s SKIP: no A8 textures on this card\n", label); IDirect3DPixelShader9_Release(ps); continue; }
        for (k = 0; k < 4; k++) IDirect3DDevice9_SetTexture(dev, k, NULL);
        ms = 0;
        switch (c->kind) {
        case RGB: case RGBA: IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t0); ms = 1; break;
        case COMP1: case COMP2: IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t0); IDirect3DDevice9_SetTexture(dev, 1, (IDirect3DBaseTexture9 *)t1); ms = 2; break;
        case YCBCR: IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)ty); IDirect3DDevice9_SetTexture(dev, 1, (IDirect3DBaseTexture9 *)tcb);
                    IDirect3DDevice9_SetTexture(dev, 2, (IDirect3DBaseTexture9 *)tcr); ms = 3; break;
        case SOLID: ms = 0; break;
        }
        if (c->mask) IDirect3DDevice9_SetTexture(dev, ms, (IDirect3DBaseTexture9 *)(a8mask ? tm8 : tm));
        IDirect3DDevice9_SetRenderTarget(dev, 0, rts);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_ARGB(0x40, 0x10, 0x20, 0x30), 1.0f, 0);
        IDirect3DDevice9_SetPixelShader(dev, ps);
        {   float c0[4] = { OP, 1131.0f, 642.0f, -377.0f };   /* like Mypal: opacity in .x, leftover values in y/z/w */
            if (c->kind == SOLID) IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, SOLIDC, 1);
            else IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c0, 1);
            if (c->kind == YCBCR) IDirect3DDevice9_SetPixelShaderConstantF(dev, 1, &M601[0][0], 3);
        }
        IDirect3DDevice9_BeginScene(dev);
        hr = IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(VTX));
        IDirect3DDevice9_EndScene(dev);
        if (SUCCEEDED(hr)) hr = IDirect3DDevice9_GetRenderTargetData(dev, rts, sys);
        if (SUCCEEDED(hr)) {
            D3DLOCKED_RECT lr; DWORD px = 0;
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) { px = ((DWORD *)((BYTE *)lr.pBits + 8 * lr.Pitch))[8]; IDirect3DSurface9_UnlockRect(sys); }
            got[0] = ((px >> 16) & 255) / 255.f; got[1] = ((px >> 8) & 255) / 255.f; got[2] = (px & 255) / 255.f; got[3] = (px >> 24) / 255.f;
        } else got[0] = got[1] = got[2] = got[3] = -1;
        expect(c, e);
        for (k = 0; k < 4; k++) if (fabs(got[k] - e[k]) > (c->kind == YCBCR ? 6 / 255.f : 4 / 255.f)) ok = 0;
        fprintf(o, "%-26s %s  got %.3f %.3f %.3f %.3f  want %.3f %.3f %.3f %.3f  (draw hr %08lx)\n", label, ok ? "PASS" : "FAIL",
                got[0], got[1], got[2], got[3], e[0], e[1], e[2], e[3], hr);
        if (ok) pass++; else fail++;
        IDirect3DDevice9_SetPixelShader(dev, NULL); IDirect3DPixelShader9_Release(ps);
    }
    fprintf(o, "%s: %d passed, %d failed\n", fail ? "FAILED" : "ALL PASS", pass, fail);
    fclose(o);
    return fail;
}
