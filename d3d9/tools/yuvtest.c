/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * yuvtest <gfxd3d9.dll> <YCbCr ps_2_0 .bin> [out.txt] - the YCbCr path exactly as Gecko's Direct3D 9 compositor drives it:
 * A8 planes (Y 640x360, Cb/Cr 320x180) created through the layer (L8 stand-ins on cards without A8), filled in
 * D3DPOOL_SYSTEMMEM and copied to D3DPOOL_DEFAULT with UpdateSurface (rect + point, as Gecko), sampled with the given
 * filter, drawn full-size and read back at the 7 colour bars of SMPTE bars (the plane bytes Mypal uploaded on a real
 * Windows 98 PC). Variants switch one factor at a time: managed pool / point filter / power-of-two size, to isolate a
 * difference between the hardware paths. Expected colours: BT.601 limited range, as ffmpeg decodes them.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <math.h>

typedef IDirect3D9 *(WINAPI *T_C9)(UINT);
typedef struct { float x, y, z, rhw, u0, v0, u1, v1, u2, v2, u3, v3; } VTX;   /* t0..t3 as the layer's vertex shader remap writes them */
#define FVF (D3DFVF_XYZRHW | D3DFVF_TEX4)
static const BYTE YB[7] = { 180, 162, 131, 112, 84, 65, 35 }, CB[7] = { 128, 44, 156, 72, 184, 100, 212 }, CR[7] = { 128, 142, 44, 58, 198, 212, 114 };
static const float M601[3][4] = { { 1.164f, 0.0f, 1.596f, 0 }, { 1.164f, -0.391f, -0.813f, 0 }, { 1.164f, 2.017f, 0.0f, 0 } };

static IDirect3DTexture9 *plane(IDirect3DDevice9 *d, UINT w, UINT h, const BYTE *bars, int managed)
{
    IDirect3DTexture9 *t = NULL, *s = NULL; D3DLOCKED_RECT lr; UINT x, y;
    if (managed) {
        if (FAILED(IDirect3DDevice9_CreateTexture(d, w, h, 1, 0, D3DFMT_A8, D3DPOOL_MANAGED, &t, NULL))) return NULL;
        if (SUCCEEDED(IDirect3DTexture9_LockRect(t, 0, &lr, NULL, 0))) {
            for (y = 0; y < h; y++) for (x = 0; x < w; x++) ((BYTE *)lr.pBits)[y * lr.Pitch + x] = bars[x * 7 / w];
            IDirect3DTexture9_UnlockRect(t, 0);
        }
        return t;
    }
    if (FAILED(IDirect3DDevice9_CreateTexture(d, w, h, 1, 0, D3DFMT_A8, D3DPOOL_SYSTEMMEM, &s, NULL))) return NULL;
    if (FAILED(IDirect3DDevice9_CreateTexture(d, w, h, 1, 0, D3DFMT_A8, D3DPOOL_DEFAULT, &t, NULL))) { IDirect3DTexture9_Release(s); return NULL; }
    if (SUCCEEDED(IDirect3DTexture9_LockRect(s, 0, &lr, NULL, 0))) {
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) ((BYTE *)lr.pBits)[y * lr.Pitch + x] = bars[x * 7 / w];
        IDirect3DTexture9_UnlockRect(s, 0);
    }
    {   IDirect3DSurface9 *ss = NULL, *ds = NULL; RECT r = { 0, 0, (LONG)w, (LONG)h }; POINT p = { 0, 0 };
        IDirect3DTexture9_GetSurfaceLevel(s, 0, &ss); IDirect3DTexture9_GetSurfaceLevel(t, 0, &ds);
        IDirect3DDevice9_UpdateSurface(d, ss, &r, ds, &p);
        IDirect3DSurface9_Release(ss); IDirect3DSurface9_Release(ds); }
    IDirect3DTexture9_Release(s);
    return t;
}

int main(int argc, char **argv)
{
    FILE *o = fopen(argc > 3 ? argv[3] : "yuvtest.txt", "w"); HMODULE m; T_C9 c9; IDirect3D9 *d3; IDirect3DDevice9 *dev = NULL;
    D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr; static DWORD code[4096]; FILE *f; IDirect3DPixelShader9 *ps = NULL;
    IDirect3DTexture9 *rt = NULL; IDirect3DSurface9 *rts = NULL, *sys = NULL; int v, b, k;
    static const struct { const char *name; int managed, point, pot; } VAR[] = {
        { "as Gecko: SYSTEMMEM->DEFAULT, linear, 640x360", 0, 0, 0 },
        { "managed pool", 1, 0, 0 }, { "point filter", 0, 1, 0 }, { "power-of-two 512x256", 0, 0, 1 }, { "managed+point+pot", 1, 1, 1 } };
    if (!o || argc < 3) return 2;
    if (!(m = LoadLibraryA(argv[1])) || !(c9 = (T_C9)(void *)GetProcAddress(m, "Direct3DCreate9")) || !(d3 = c9(D3D_SDK_VERSION))) { fprintf(o, "no layer\n"); return 3; }
    w = CreateWindowA("STATIC", "yuvtest", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.BackBufferFormat = D3DFMT_UNKNOWN; pp.hDeviceWindow = w;
    pp.BackBufferWidth = 64; pp.BackBufferHeight = 64;
    if (FAILED(hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "CreateDevice %08lx\n", hr); return 4; }
    if (!(f = fopen(argv[2], "rb"))) { fprintf(o, "no shader file\n"); return 5; }
    fread(code, 1, sizeof code, f); fclose(f);
    if (FAILED(hr = IDirect3DDevice9_CreatePixelShader(dev, code, &ps))) { fprintf(o, "CreatePixelShader %08lx\n", hr); return 6; }
    IDirect3DDevice9_CreateTexture(dev, 700, 64, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL);
    IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rts);
    IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 700, 64, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
    for (v = 0; v < (int)(sizeof(VAR) / sizeof(VAR[0])); v++) {
        UINT yw = VAR[v].pot ? 512 : 640, yh = VAR[v].pot ? 256 : 360, cw = yw / 2, ch = yh / 2;
        IDirect3DTexture9 *ty = plane(dev, yw, yh, YB, VAR[v].managed), *tcb = plane(dev, cw, ch, CB, VAR[v].managed), *tcr = plane(dev, cw, ch, CR, VAR[v].managed);
        VTX q[4] = { { -0.5f, -0.5f, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 }, { 699.5f, -0.5f, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0 },
                     { -0.5f, 63.5f, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1 }, { 699.5f, 63.5f, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1 } };
        float c0[4] = { 1.0f, 0.0f, 854.0f, 480.0f }; int bad = 0;
        fprintf(o, "-- %s: planes %s\n", VAR[v].name, ty && tcb && tcr ? "ok" : "FAILED");
        if (!ty || !tcb || !tcr) continue;
        for (k = 0; k < 3; k++) {
            IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MINFILTER, VAR[v].point ? D3DTEXF_POINT : D3DTEXF_LINEAR);
            IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MAGFILTER, VAR[v].point ? D3DTEXF_POINT : D3DTEXF_LINEAR);
            IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        }
        IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
        IDirect3DDevice9_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
        IDirect3DDevice9_SetFVF(dev, FVF);
        /* Gecko's order: constants while another shader is bound, then the shader, then the textures */
        IDirect3DDevice9_SetPixelShaderConstantF(dev, 1, &M601[0][0], 3);
        IDirect3DDevice9_SetPixelShader(dev, ps);
        IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c0, 1);
        IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)ty); IDirect3DDevice9_SetTexture(dev, 1, (IDirect3DBaseTexture9 *)tcb);
        IDirect3DDevice9_SetTexture(dev, 2, (IDirect3DBaseTexture9 *)tcr);
        IDirect3DDevice9_SetRenderTarget(dev, 0, rts);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
        IDirect3DDevice9_BeginScene(dev); hr = IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
        IDirect3DDevice9_GetRenderTargetData(dev, rts, sys);
        {   D3DLOCKED_RECT lr;
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
                for (b = 0; b < 7; b++) {
                    DWORD px = ((DWORD *)((BYTE *)lr.pBits + 32 * lr.Pitch))[700 * (2 * b + 1) / 14];
                    float yy = YB[b] / 255.f - 0.0627499968f, cb = CB[b] / 255.f - 0.50195998f, cr = CR[b] / 255.f - 0.50195998f, e[3]; int g[3], j, ok = 1;
                    for (j = 0; j < 3; j++) { e[j] = M601[j][0] * yy + M601[j][1] * cb + M601[j][2] * cr; e[j] = e[j] < 0 ? 0 : e[j] > 1 ? 1 : e[j]; }
                    g[0] = (px >> 16) & 255; g[1] = (px >> 8) & 255; g[2] = px & 255;
                    for (j = 0; j < 3; j++) if (fabs(g[j] - e[j] * 255) > 8) ok = 0;
                    if (!ok) bad++;
                    fprintf(o, "  bar %d: got %3d %3d %3d  want %3.0f %3.0f %3.0f %s\n", b, g[0], g[1], g[2], e[0] * 255, e[1] * 255, e[2] * 255, ok ? "" : "<-");
                }
                IDirect3DSurface9_UnlockRect(sys);
            }
        }
        fprintf(o, "   %s (draw hr %08lx)\n", bad ? "FAIL" : "PASS", hr);
        for (k = 0; k < 3; k++) IDirect3DDevice9_SetTexture(dev, k, NULL);
        IDirect3DTexture9_Release(ty); IDirect3DTexture9_Release(tcb); IDirect3DTexture9_Release(tcr);
    }
    fclose(o);
    return 0;
}
