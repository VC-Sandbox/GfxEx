/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * npotpair [out.txt] - which texture stages share the driver's non-power-of-two coordinate state? For every ordered
 * pair of stages (a, b) of the 6 a ps_1_4 shader can sample: a 640x360 L8 gradient on stage a, a 320x180 one on stage b,
 * nothing else bound, point filtering, each stage read through its own coordinate register; reports whether stage a
 * still reads all 640 texels and stage b all 320. (npot2test on a Radeon 9000, Windows 98: stage 0 took stage 2's
 * clamp.)
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

typedef struct XB { struct XBV *v; } XB;
typedef struct XBV { void *qi, *ar; ULONG (WINAPI *Release)(XB *); void *(WINAPI *Ptr)(XB *); DWORD (WINAPI *Size)(XB *); } XBV;
typedef HRESULT (WINAPI *T_ASM)(LPCSTR, UINT, const void *, void *, DWORD, XB **, XB **);
typedef struct { float x, y, z, rhw, t[6][2]; } VTX;

static IDirect3DTexture9 *grad(IDirect3DDevice9 *d, UINT w, UINT h)
{
    IDirect3DTexture9 *t = NULL; D3DLOCKED_RECT lr; UINT x, y;
    if (FAILED(IDirect3DDevice9_CreateTexture(d, w, h, 1, 0, D3DFMT_L8, D3DPOOL_MANAGED, &t, NULL))) return NULL;
    if (SUCCEEDED(IDirect3DTexture9_LockRect(t, 0, &lr, NULL, 0))) {
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) ((BYTE *)lr.pBits)[y * lr.Pitch + x] = (BYTE)(x * 255 / (w - 1));
        IDirect3DTexture9_UnlockRect(t, 0);
    }
    return t;
}

int main(int argc, char **argv)
{
    FILE *o = fopen(argc > 1 ? argv[1] : "npotpair.txt", "w"); IDirect3D9 *d3; IDirect3DDevice9 *dev; D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr;
    T_ASM as = NULL; int i, k, a, b; IDirect3DTexture9 *big, *small, *rt = NULL; IDirect3DSurface9 *rs = NULL, *sys = NULL; UINT rw = 640, rh = 32;
    VTX q[4];
    {   static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_24.dll" };
        for (i = 0; i < 4 && !as; i++) { HMODULE m = LoadLibraryA(n[i]); if (m) as = (T_ASM)(void *)GetProcAddress(m, "D3DXAssembleShader"); } }
    if (!o || !as || !(d3 = Direct3DCreate9(D3D_SDK_VERSION))) return 2;
    w = CreateWindowA("STATIC", "npotpair", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.BackBufferFormat = D3DFMT_UNKNOWN; pp.hDeviceWindow = w;
    pp.BackBufferWidth = 64; pp.BackBufferHeight = 64;
    if (FAILED(hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "CreateDevice %08lx\n", hr); return 3; }
    big = grad(dev, 640, 360); small = grad(dev, 320, 180);
    IDirect3DDevice9_CreateTexture(dev, rw, rh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL);
    IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rs);
    IDirect3DDevice9_CreateOffscreenPlainSurface(dev, rw, rh, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
    for (k = 0; k < 4; k++) {
        q[k].x = (k & 1) ? rw - 0.5f : -0.5f; q[k].y = (k & 2) ? rh - 0.5f : -0.5f; q[k].z = 0; q[k].rhw = 1;
        for (i = 0; i < 6; i++) { q[k].t[i][0] = (k & 1) ? 1.f : 0.f; q[k].t[i][1] = (k & 2) ? 1.f : 0.f; }
    }
    for (k = 0; k < 6; k++) {
        IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MINFILTER, D3DTEXF_POINT); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX6);
    IDirect3DDevice9_SetRenderTarget(dev, 0, rs);
    fprintf(o, "640-wide texture on stage a, 320-wide on stage b: per pair 'a/b' ok or the texel where a stage stopped\n");
    {   static const DWORD AM[] = { D3DTADDRESS_CLAMP, D3DTADDRESS_WRAP, D3DTADDRESS_MIRROR, D3DTADDRESS_BORDER };
        static const char *const AN[] = { "CLAMP", "WRAP", "MIRROR", "BORDER" }; int am, sa;
        for (sa = 0; sa < 2; sa++) for (am = 0; am < 4; am++) {
            char src[256]; XB *bb = NULL, *e = NULL; IDirect3DPixelShader9 *ps = NULL; D3DLOCKED_RECT lr; int x, y;
            DWORD m = AM[am];
            wsprintfA(src, "ps_1_4\ntexld r0, t0\ntexld r2, t2\nmov r0.r, r0.b\nmov r0.g, r2.b\nmov r0.b, r2.b\nmov r0.a, r2.b\n");
            if (FAILED(as(src, lstrlenA(src), NULL, NULL, 0, &bb, &e)) || FAILED(IDirect3DDevice9_CreatePixelShader(dev, (DWORD *)bb->v->Ptr(bb), &ps))) continue;
            /* sa 0: mode on stage 0 only (the affected one); sa 1: on both stages */
            for (k = 0; k < 6; k++) { DWORD mm = (k == 0 || (sa && k == 2)) ? m : D3DTADDRESS_CLAMP;
                IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, mm); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, mm); IDirect3DDevice9_SetTexture(dev, k, NULL); }
            IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)big); IDirect3DDevice9_SetTexture(dev, 2, (IDirect3DBaseTexture9 *)small);
            IDirect3DDevice9_SetPixelShader(dev, ps);
            IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
            IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
            IDirect3DDevice9_GetRenderTargetData(dev, rs, sys);
            fprintf(o, "stage 0 640 / stage 2 320, %s on %s:", AN[am], sa ? "both" : "stage 0");
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
                for (y = 4; y < 32; y += 24) for (x = 0; x < 8; x++) {
                    UINT px = rw * (2 * x + 1) / 16; DWORD v = ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[px];
                    fprintf(o, " %u/%d", px, (int)(((v >> 16) & 255) * 639 + 127) / 255);
                }
                IDirect3DSurface9_UnlockRect(sys);
            }
            fprintf(o, "\n");
            IDirect3DDevice9_SetPixelShader(dev, NULL); IDirect3DPixelShader9_Release(ps);
        }
        for (k = 0; k < 6; k++) { IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP); }
    }
    for (a = 0; a < 1; a++) for (b = 2; b < 3; b++) {
        char src[256]; XB *bb = NULL, *e = NULL; IDirect3DPixelShader9 *ps = NULL; D3DLOCKED_RECT lr; int maxa = 0, maxb = 0;
        if (a == b) continue;
        wsprintfA(src, "ps_1_4\ntexld r%d, t%d\ntexld r%d, t%d\nmov r0.r, r%d.b\nmov r0.g, r%d.b\nmov r0.b, r%d.b\nmov r0.a, r%d.b\n", a, a, b, b, a, b, b, b);
        if (FAILED(as(src, lstrlenA(src), NULL, NULL, 0, &bb, &e)) || FAILED(IDirect3DDevice9_CreatePixelShader(dev, (DWORD *)bb->v->Ptr(bb), &ps))) { fprintf(o, "%d/%d shader failed\n", a, b); continue; }
        for (k = 0; k < 6; k++) IDirect3DDevice9_SetTexture(dev, k, NULL);
        IDirect3DDevice9_SetTexture(dev, a, (IDirect3DBaseTexture9 *)big); IDirect3DDevice9_SetTexture(dev, b, (IDirect3DBaseTexture9 *)small);
        IDirect3DDevice9_SetPixelShader(dev, ps);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
        IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
        IDirect3DDevice9_GetRenderTargetData(dev, rs, sys);
        if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
            DWORD v = ((DWORD *)((BYTE *)lr.pBits + 16 * lr.Pitch))[rw - 1];
            maxa = (int)(((v >> 16) & 255) * 639 + 127) / 255; maxb = (int)((v & 255) * 319 + 127) / 255;
            IDirect3DSurface9_UnlockRect(sys);
        }
        fprintf(o, "  %d/%d: a %s b %s", a, b, maxa >= 636 ? "ok" : "", maxb >= 316 ? "ok" : "");
        if (maxa < 636) fprintf(o, "(a stops at %d)", maxa);
        if (maxb < 316) fprintf(o, "(b stops at %d)", maxb);
        fprintf(o, "\n");
        IDirect3DDevice9_SetPixelShader(dev, NULL); IDirect3DPixelShader9_Release(ps);
    }
    fclose(o);
    return 0;
}
