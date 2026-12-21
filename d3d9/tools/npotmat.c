/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * npotmat [out.txt] - full matrix: textures of sizes A and B (power of two or not) on texture stages a and b
 * (all 30 ordered pairs of the 6 ps_1_4 stages), nothing else bound, point filtering, own coordinate register each.
 * Each stage holds a gradient in x and y; the report marks a pair "." when both stages read their whole texture
 * correctly, else "A" / "B" / "AB" for the stage(s) that read wrong. For the Radeon 9000 NPOT bug (npotpair).
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct XB { struct XBV *v; } XB;
typedef struct XBV { void *qi, *ar; ULONG (WINAPI *Release)(XB *); void *(WINAPI *Ptr)(XB *); DWORD (WINAPI *Size)(XB *); } XBV;
typedef HRESULT (WINAPI *T_ASM)(LPCSTR, UINT, const void *, void *, DWORD, XB **, XB **);
typedef struct { float x, y, z, rhw, t[6][2]; } VTX;

/* A8L8: L = x gradient, A = y gradient */
static IDirect3DTexture9 *grad(IDirect3DDevice9 *d, UINT w, UINT h)
{
    IDirect3DTexture9 *t = NULL; D3DLOCKED_RECT lr; UINT x, y;
    if (FAILED(IDirect3DDevice9_CreateTexture(d, w, h, 1, 0, D3DFMT_A8L8, D3DPOOL_MANAGED, &t, NULL))) return NULL;
    if (SUCCEEDED(IDirect3DTexture9_LockRect(t, 0, &lr, NULL, 0))) {
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) { BYTE *p = (BYTE *)lr.pBits + y * lr.Pitch + 2 * x; p[0] = (BYTE)(x * 255 / (w - 1)); p[1] = (BYTE)(y * 255 / (h - 1)); }
        IDirect3DTexture9_UnlockRect(t, 0);
    }
    return t;
}

int main(int argc, char **argv)
{
    FILE *o = fopen(argc > 1 ? argv[1] : "npotmat.txt", "w"); IDirect3D9 *d3; IDirect3DDevice9 *dev; D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr;
    T_ASM as = NULL; int i, k, a, b, sa, sb; IDirect3DTexture9 *tex[5], *rt = NULL; IDirect3DSurface9 *rs = NULL, *sys = NULL; UINT rw = 256, rh = 256;
    static const UINT SZ[5][2] = { { 640, 360 }, { 320, 180 }, { 512, 256 }, { 256, 128 }, { 1024, 512 } };
    IDirect3DPixelShader9 *ps[6][6]; VTX q[4];
    {   static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_24.dll" };
        for (i = 0; i < 4 && !as; i++) { HMODULE m = LoadLibraryA(n[i]); if (m) as = (T_ASM)(void *)GetProcAddress(m, "D3DXAssembleShader"); } }
    if (!o || !as || !(d3 = Direct3DCreate9(D3D_SDK_VERSION))) return 2;
    w = CreateWindowA("STATIC", "npotmat", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.BackBufferFormat = D3DFMT_UNKNOWN; pp.hDeviceWindow = w;
    pp.BackBufferWidth = 64; pp.BackBufferHeight = 64;
    if (FAILED(hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "CreateDevice %08lx\n", hr); return 3; }
    for (i = 0; i < 5; i++) tex[i] = grad(dev, SZ[i][0], SZ[i][1]);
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
    for (a = 0; a < 6; a++) for (b = 0; b < 6; b++) {
        char src[256]; XB *bb = NULL, *e = NULL; ps[a][b] = NULL;
        if (a == b) continue;
        /* r = a.x  g = a.y  b = b.x  a = b.y */
        wsprintfA(src, "ps_1_4\ntexld r%d, t%d\ntexld r%d, t%d\nmov r0.r, r%d.b\nmov r0.g, r%d.a\nmov r0.b, r%d.b\nmov r0.a, r%d.a\n", a, a, b, b, a, a, b, b);
        if (FAILED(as(src, lstrlenA(src), NULL, NULL, 0, &bb, &e))) { fprintf(o, "asm %d/%d failed\n", a, b); continue; }
        IDirect3DDevice9_CreatePixelShader(dev, (DWORD *)bb->v->Ptr(bb), &ps[a][b]);
    }
    fprintf(o, "sizes: 0=640x360 1=320x180 2=512x256 3=256x128 4=1024x512.  Columns: stage pairs a/b.  '.' = both right, A/B = that stage wrong\n          ");
    for (a = 0; a < 6; a++) for (b = 0; b < 6; b++) if (a != b) fprintf(o, " %d%d", a, b);
    fprintf(o, "\n");
    for (sa = 0; sa < 5; sa++) for (sb = 0; sb < 5; sb++) {
        if (sa == sb) continue;
        fprintf(o, "A%d B%d     ", sa, sb);
        for (a = 0; a < 6; a++) for (b = 0; b < 6; b++) {
            D3DLOCKED_RECT lr; int bada = 0, badb = 0, x, y;
            if (a == b) continue;
            if (!ps[a][b]) { fprintf(o, "  ?"); continue; }
            for (k = 0; k < 6; k++) IDirect3DDevice9_SetTexture(dev, k, NULL);
            IDirect3DDevice9_SetTexture(dev, a, (IDirect3DBaseTexture9 *)tex[sa]); IDirect3DDevice9_SetTexture(dev, b, (IDirect3DBaseTexture9 *)tex[sb]);
            IDirect3DDevice9_SetPixelShader(dev, ps[a][b]);
            IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
            IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
            IDirect3DDevice9_GetRenderTargetData(dev, rs, sys);
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
                for (y = 0; y < 4; y++) for (x = 0; x < 4; x++) {
                    UINT px = rw * (2 * x + 1) / 8, py = rh * (2 * y + 1) / 8; DWORD v = ((DWORD *)((BYTE *)lr.pBits + py * lr.Pitch))[px];
                    int ex = (int)(px * 255 / rw), ey = (int)(py * 255 / rh);   /* approx. expected gradient value */
                    if (abs((int)((v >> 16) & 255) - ex) > 6 || abs((int)((v >> 8) & 255) - ey) > 6) bada = 1;
                    if (abs((int)(v & 255) - ex) > 6 || abs((int)(v >> 24) - ey) > 6) badb = 1;
                }
                IDirect3DSurface9_UnlockRect(sys);
            }
            fprintf(o, " %2s", bada && badb ? "AB" : bada ? "A" : badb ? "B" : ".");
        }
        fprintf(o, "\n");
    }
    fclose(o);
    return 0;
}
