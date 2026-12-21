/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * npottest [out.txt] - which non-power-of-two textures does the driver sample correctly in ps_1_4? (No layer: real
 * d3d9.dll.) A Radeon 9000 on Windows 98 sampled a 640x360 L8 texture wrongly in ps_1_4 while 320x180 L8 and
 * 512x256 L8 were right (yuvtest). For each format and size: a horizontal gradient (texel x holds x*255/(w-1)) is
 * drawn 1:1 with point filtering by "texld r0, t0" + a channel select, and read back at 8 positions; the report gives
 * the texel each position actually came from.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

typedef struct XB { struct XBV *v; } XB;
typedef struct XBV { void *qi, *ar; ULONG (WINAPI *Release)(XB *); void *(WINAPI *Ptr)(XB *); DWORD (WINAPI *Size)(XB *); } XBV;
typedef HRESULT (WINAPI *T_ASM)(LPCSTR, UINT, const void *, void *, DWORD, XB **, XB **);
typedef struct { float x, y, z, rhw, u0, v0; } VTX;

int main(int argc, char **argv)
{
    FILE *o = fopen(argc > 1 ? argv[1] : "npottest.txt", "w"); IDirect3D9 *d3; IDirect3DDevice9 *dev; D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr;
    T_ASM as = NULL; int i, fi, si;
    static const struct { D3DFORMAT f; const char *n; const char *sel; int bpp; } F[] = {
        { D3DFMT_L8, "L8", "mov r0, r0.b", 1 }, { D3DFMT_A8L8, "A8L8", "mov r0, r0.b", 2 }, { D3DFMT_A8R8G8B8, "A8R8G8B8", "mov r0, r0.b", 4 } };
    static const UINT W[] = { 640, 320, 854, 427, 1280, 640, 640, 512, 1024, 320, 480, 768, 640, 576, 704 };
    static const UINT H[] = { 360, 180, 480, 240, 720, 368, 512, 360, 360, 360, 360, 360, 256, 360, 360 };
    {   static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_24.dll" };
        for (i = 0; i < 4 && !as; i++) { HMODULE m = LoadLibraryA(n[i]); if (m) as = (T_ASM)(void *)GetProcAddress(m, "D3DXAssembleShader"); } }
    if (!o || !as || !(d3 = Direct3DCreate9(D3D_SDK_VERSION))) return 2;
    w = CreateWindowA("STATIC", "npottest", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.BackBufferFormat = D3DFMT_UNKNOWN; pp.hDeviceWindow = w;
    pp.BackBufferWidth = 64; pp.BackBufferHeight = 64;
    if (FAILED(hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "CreateDevice %08lx\n", hr); return 3; }
    for (fi = 0; fi < 2; fi++) {
        char src[128]; XB *b = NULL, *e = NULL; IDirect3DPixelShader9 *ps = NULL;
        wsprintfA(src, "ps_1_4\ntexld r0, t0\n%s\n", F[fi].sel);
        if (FAILED(as(src, lstrlenA(src), NULL, NULL, 0, &b, &e)) || FAILED(IDirect3DDevice9_CreatePixelShader(dev, (DWORD *)b->v->Ptr(b), &ps))) { fprintf(o, "%s: shader failed\n", F[fi].n); continue; }
        for (si = 0; si < (int)(sizeof(W) / sizeof(W[0])); si++) {
            UINT tw = W[si], th = H[si]; IDirect3DTexture9 *t = NULL, *rt = NULL; IDirect3DSurface9 *rs = NULL, *sys = NULL; D3DLOCKED_RECT lr; UINT x, y; int k;
            VTX q[4] = { { -0.5f, -0.5f, 0, 1, 0, 0 }, { tw - 0.5f, -0.5f, 0, 1, 1, 0 }, { -0.5f, th - 0.5f, 0, 1, 0, 1 }, { tw - 0.5f, th - 0.5f, 0, 1, 1, 1 } };
            if (FAILED(IDirect3DDevice9_CreateTexture(dev, tw, th, 1, 0, F[fi].f, D3DPOOL_MANAGED, &t, NULL))) { fprintf(o, "%-8s %4ux%u: no texture\n", F[fi].n, tw, th); continue; }
            if (SUCCEEDED(IDirect3DTexture9_LockRect(t, 0, &lr, NULL, 0))) {
                for (y = 0; y < th; y++) for (x = 0; x < tw; x++) {
                    BYTE g = (BYTE)(x * 255 / (tw - 1)); BYTE *p = (BYTE *)lr.pBits + y * lr.Pitch + x * F[fi].bpp;
                    if (F[fi].bpp == 1) p[0] = g; else if (F[fi].bpp == 2) { p[0] = g; p[1] = 255; } else { p[0] = g; p[1] = g; p[2] = g; p[3] = 255; }
                }
                IDirect3DTexture9_UnlockRect(t, 0);
            }
            IDirect3DDevice9_CreateTexture(dev, tw, th, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL);
            IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rs);
            IDirect3DDevice9_CreateOffscreenPlainSurface(dev, tw, th, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
            IDirect3DDevice9_SetRenderTarget(dev, 0, rs);
            IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
            IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX1);
            IDirect3DDevice9_SetPixelShader(dev, ps); IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t);
            IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
            IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
            IDirect3DDevice9_GetRenderTargetData(dev, rs, sys);
            fprintf(o, "%-8s %4ux%u pitch %4d:", F[fi].n, tw, th, lr.Pitch);
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
                int ok = 1;
                for (k = 0; k < 8; k++) {
                    UINT px = tw * (2 * k + 1) / 16; DWORD v = ((DWORD *)((BYTE *)lr.pBits + (th / 2) * lr.Pitch))[px]; int got = v & 255;
                    int from = (int)((got * (tw - 1) + 127) / 255);           /* texel the value came from */
                    if (abs(from - (int)px) > (int)(tw / 255) + 2) ok = 0;
                    fprintf(o, " %u->%d", px, from);
                }
                fprintf(o, "  %s\n", ok ? "ok" : "WRONG");
                IDirect3DSurface9_UnlockRect(sys);
            }
            IDirect3DDevice9_SetTexture(dev, 0, NULL);
            IDirect3DSurface9_Release(sys); IDirect3DSurface9_Release(rs); IDirect3DTexture9_Release(rt); IDirect3DTexture9_Release(t);
        }
        IDirect3DPixelShader9_Release(ps);
    }
    fclose(o);
    return 0;
}
