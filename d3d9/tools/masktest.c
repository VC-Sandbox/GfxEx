/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * masktest <d3d9 layer dll> <YCbCr-with-mask ps_2_0 .bin> [out.txt] - three things YouTube made fail in Gecko's compositor:
 * 1. video planes drawn through a mask (rounded player corners) at several plane/mask sizes: 7 colour bars, the mask opaque
 *    in the upper left quarter; read back in every bar, and 8 pixels from both sides of the mask's edges;
 * 2. (argument 4: how many) more 512x512 textures in D3DPOOL_DEFAULT than the card's memory holds: all must be created, and each must
 *    show its own colour when drawn afterwards.
 * 3. ten window-sized textures (1400x1021): each must show its own colour, the first ones also after the last was drawn.
 * Run it under an exe name listed in GfxEx\D3D9 "Programs" (e.g. as YUVTEST.EXE).
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
typedef IDirect3D9 *(WINAPI *T_C9)(UINT);
typedef struct { float x, y, z, rhw, u[4][2], m[2][4]; } VTX;              /* t0..t3 video, t4 and t5 mask (x, y, z, w = z), as the layer's twin */
#define FVF (D3DFVF_XYZRHW | D3DFVF_TEX6 | D3DFVF_TEXCOORDSIZE4(4) | D3DFVF_TEXCOORDSIZE4(5))
static const BYTE YB[7] = { 180, 162, 131, 112, 84, 65, 35 }, CB[7] = { 128, 44, 156, 72, 184, 100, 212 }, CR[7] = { 128, 142, 44, 58, 198, 212, 114 };
static const float M601[3][4] = { { 1.164f, 0.0f, 1.596f, 0 }, { 1.164f, -0.391f, -0.813f, 0 }, { 1.164f, 2.017f, 0.0f, 0 } };
static IDirect3DDevice9 *dev; static FILE *o;
static IDirect3DTexture9 *tex(UINT w, UINT h, D3DFORMAT f, const BYTE *bars, int half, DWORD fill, HRESULT *phr)
{
    IDirect3DTexture9 *t = NULL, *s = NULL; D3DLOCKED_RECT lr; UINT x, y; IDirect3DSurface9 *ss, *ds; RECT r = { 0, 0, (LONG)w, (LONG)h }; POINT p = { 0, 0 }; HRESULT hr;
    if (FAILED(hr = IDirect3DDevice9_CreateTexture(dev, w, h, 1, 0, f, D3DPOOL_DEFAULT, &t, NULL))) { if (phr) *phr = hr; return NULL; }
    if (FAILED(hr = IDirect3DDevice9_CreateTexture(dev, w, h, 1, 0, f, D3DPOOL_SYSTEMMEM, &s, NULL))) { if (phr) *phr = hr; IDirect3DTexture9_Release(t); return NULL; }
    IDirect3DTexture9_LockRect(s, 0, &lr, NULL, 0);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        BYTE *l = (BYTE *)lr.pBits + y * lr.Pitch;
        if (f == D3DFMT_A8) l[x] = bars ? bars[x * 7 / w] : half ? (x < w / 2 && y < h / 2 ? 255 : 0) : 255; else ((DWORD *)l)[x] = fill;
    }
    IDirect3DTexture9_UnlockRect(s, 0);
    IDirect3DTexture9_GetSurfaceLevel(s, 0, &ss); IDirect3DTexture9_GetSurfaceLevel(t, 0, &ds);
    hr = IDirect3DDevice9_UpdateSurface(dev, ss, &r, ds, &p); if (phr) *phr = hr;
    IDirect3DSurface9_Release(ss); IDirect3DSurface9_Release(ds); IDirect3DTexture9_Release(s);
    return t;
}
int main(int argc, char **argv)
{
    static const UINT SZ[][4] = { { 640, 360, 600, 340 }, { 232, 144, 920, 570 }, { 232, 144, 726, 450 }, { 640, 360, 920, 570 }, { 774, 480, 800, 450 }, { 774, 480, 1240, 698 }, { 854, 480, 600, 700 }, { 1280, 720, 920, 570 }, { 512, 256, 512, 256 }, { 854, 480, 400, 700 }, { 854, 480, 1240, 200 } };
    HMODULE m; T_C9 c9; IDirect3D9 *d3; D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr; static DWORD code[4096]; FILE *f; IDirect3DPixelShader9 *ps = NULL;
    IDirect3DTexture9 *rt = NULL; IDirect3DSurface9 *rts = NULL, *sys = NULL; D3DLOCKED_RECT lr; int v, b, k, j, allbad = 0;
    static IDirect3DTexture9 *many[400]; static const float c0[4] = { 1, 0, 0, 0 };
    if (argc < 3 || !(o = fopen(argc > 3 ? argv[3] : "masktest.txt", "w"))) return 2;
    if (!(m = LoadLibraryA(argv[1])) || !(c9 = (T_C9)(void *)GetProcAddress(m, "Direct3DCreate9")) || !(d3 = c9(D3D_SDK_VERSION))) { fprintf(o, "no layer\n"); return 3; }
    w = CreateWindowA("STATIC", "masktest", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.BackBufferFormat = D3DFMT_UNKNOWN; pp.hDeviceWindow = w; pp.BackBufferWidth = 64; pp.BackBufferHeight = 64;
    if (FAILED(hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "CreateDevice %08lx\n", hr); return 4; }
    if (!(f = fopen(argv[2], "rb"))) { fprintf(o, "no shader file\n"); return 5; }
    fread(code, 1, sizeof code, f); fclose(f);
    if (FAILED(hr = IDirect3DDevice9_CreatePixelShader(dev, code, &ps))) { fprintf(o, "CreatePixelShader %08lx\n", hr); return 6; }
    IDirect3DDevice9_CreateTexture(dev, 700, 512, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL); IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rts);
    IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 700, 512, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    for (k = 0; k < 4; k++) { IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP); }
    IDirect3DDevice9_SetFVF(dev, FVF);
    for (v = 0; v < (int)(sizeof(SZ) / sizeof(SZ[0])); v++) {
        UINT yw = SZ[v][0], yh = SZ[v][1]; IDirect3DTexture9 *t[4]; VTX q[4]; int bad = 0; char got[256] = "";
        t[0] = tex(yw, yh, D3DFMT_A8, YB, 0, 0, NULL); t[1] = tex(yw / 2, yh / 2, D3DFMT_A8, CB, 0, 0, NULL); t[2] = tex(yw / 2, yh / 2, D3DFMT_A8, CR, 0, 0, NULL); t[3] = tex(SZ[v][2], SZ[v][3], D3DFMT_A8, NULL, 1, 0, NULL);
        for (k = 0; k < 4; k++) { float X = (float)(k & 1), Y = (float)(k >> 1); q[k].x = X * 700 - 0.5f; q[k].y = Y * 512 - 0.5f; q[k].z = 0; q[k].rhw = 1;
            for (j = 0; j < 4; j++) { q[k].u[j][0] = X; q[k].u[j][1] = Y; } for (j = 0; j < 2; j++) { q[k].m[j][0] = X; q[k].m[j][1] = Y; q[k].m[j][2] = q[k].m[j][3] = 1; } }
        IDirect3DDevice9_SetPixelShaderConstantF(dev, 1, &M601[0][0], 3); IDirect3DDevice9_SetPixelShader(dev, ps); IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c0, 1);
        for (k = 0; k < 4; k++) IDirect3DDevice9_SetTexture(dev, k, (IDirect3DBaseTexture9 *)t[k]);
        IDirect3DDevice9_SetRenderTarget(dev, 0, rts); IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF808080, 1.0f, 0);
        IDirect3DDevice9_BeginScene(dev); hr = IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
        IDirect3DDevice9_GetRenderTargetData(dev, rts, sys);
        if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
            static const int PX[9] = { 50, 150, 250, 342, 358, 450, 550, 650, 20 }, PY[4] = { 40, 248, 264, 480 }; int row, col;
            for (row = 0; row < 4; row++) for (col = 0; col < 9; col++) {
                DWORD px = ((DWORD *)((BYTE *)lr.pBits + PY[row] * lr.Pitch))[PX[col]]; int ok = 1; float yy, cb, cr;
                b = PX[col] * 7 / 700; yy = YB[b] / 255.f - 0.0627499968f; cb = CB[b] / 255.f - 0.50195998f; cr = CR[b] / 255.f - 0.50195998f;
                for (j = 0; j < 3; j++) { float e = PX[col] < 350 && PY[row] < 256 ? M601[j][0] * yy + M601[j][1] * cb + M601[j][2] * cr : 0; int g = (px >> (16 - 8 * j)) & 255; e = e < 0 ? 0 : e > 1 ? 1 : e; if (fabs(g - e * 255) > 8) ok = 0; }
                if (!ok) { bad++; if (bad <= 4) sprintf(got + strlen(got), " (%d,%d) %06lx", PX[col], PY[row], px & 0xFFFFFF); }
            }
            IDirect3DSurface9_UnlockRect(sys);
        } else bad = 99;
        fprintf(o, "%s Y %4ux%-4u mask %4ux%-4u draw %08lx: %d of 36 points wrong%s\n", bad ? "FAIL" : "PASS", yw, yh, SZ[v][2], SZ[v][3], hr, bad, got); fflush(o); allbad += bad != 0;
        for (k = 0; k < 4; k++) { IDirect3DDevice9_SetTexture(dev, k, NULL); if (t[k]) IDirect3DTexture9_Release(t[k]); }
    }
    {   int made = 0, right = 0, n = argc > 4 ? atoi(argv[4]) : 48; HRESULT first = 0; DWORD t0 = GetTickCount();                    /* 1 MB each */
        if (n > 400) n = 400;
        fprintf(o, "GetAvailableTextureMem %u MB\n", IDirect3DDevice9_GetAvailableTextureMem(dev) >> 20);
        for (k = 0; k < n; k++) { HRESULT h = 0; many[k] = tex(512, 512, D3DFMT_X8R8G8B8, NULL, 0, 0xFF000000u | ((DWORD)(k * 5 + 10) % 256 << 16) | ((DWORD)(k * 37) % 256 << 8) | (DWORD)(k * 3) % 256, &h); if (many[k]) made++; else { if (!first) { first = h; fprintf(o, "first failure at texture %d\n", k); } if (k - made > 3) { n = k + 1; break; } } }
        fprintf(o, "memory: %d of %d textures made in %lu ms, first error %08lx\n", made, n, GetTickCount() - t0, first); fflush(o);
        IDirect3DDevice9_SetPixelShader(dev, NULL); IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        IDirect3DDevice9_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        for (k = 0; k < n; k++) if (many[k]) { VTX q[4]; DWORD px = 0, want = ((DWORD)(k * 5 + 10) % 256 << 16) | ((DWORD)(k * 37) % 256 << 8) | (DWORD)(k * 3) % 256;
            for (j = 0; j < 4; j++) { memset(&q[j], 0, sizeof(VTX)); q[j].x = (j & 1) * 700 - 0.5f; q[j].y = (j >> 1) * 64 - 0.5f; q[j].rhw = 1; q[j].u[0][0] = (float)(j & 1); q[j].u[0][1] = (float)(j >> 1); }
            IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)many[k]); IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
            IDirect3DDevice9_GetRenderTargetData(dev, rts, sys);
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) { px = ((DWORD *)((BYTE *)lr.pBits + 32 * lr.Pitch))[350] & 0xFFFFFF; IDirect3DSurface9_UnlockRect(sys); }
            if (px == want) right++; else if (k - right < 3) fprintf(o, "  texture %d shows %06lx, want %06lx\n", k, px, want); }
        fprintf(o, "%s memory: %d of %d show their own colour\n", made == n && right == n ? "PASS" : "FAIL", right, n); allbad += !(made == n && right == n); }
    for (k = 0; k < 400; k++) if (many[k]) { IDirect3DDevice9_SetTexture(dev, 0, NULL); IDirect3DTexture9_Release(many[k]); many[k] = NULL; }
    {   int right = 0, made = 0; HRESULT h = 0, first = 0;
        for (k = 0; k < 10; k++) { many[k] = tex(1400, 1021, D3DFMT_X8R8G8B8, NULL, 0, 0xFF102030u + (DWORD)k * 0x0A0B0Cu, &h); if (many[k]) made++; else if (!first) first = h; }
        for (b = 0; b < 20; b++) if (many[k = b % 10]) { VTX q[4]; DWORD px = 0;
            for (j = 0; j < 4; j++) { memset(&q[j], 0, sizeof(VTX)); q[j].x = (j & 1) * 700 - 0.5f; q[j].y = (j >> 1) * 64 - 0.5f; q[j].rhw = 1; q[j].u[0][0] = (float)(j & 1); q[j].u[0][1] = (float)(j >> 1); }
            IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)many[k]); IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
            IDirect3DDevice9_GetRenderTargetData(dev, rts, sys);
            if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) { px = ((DWORD *)((BYTE *)lr.pBits + 32 * lr.Pitch))[350] & 0xFFFFFF; IDirect3DSurface9_UnlockRect(sys); }
            if (px == ((0x102030u + (DWORD)k * 0x0A0B0Cu) & 0xFFFFFF)) right++; }
        fprintf(o, "%s window-sized: %d of 10 made (first error %08lx), %d of 20 draws right\n", made == 10 && right == 20 ? "PASS" : "FAIL", made, first, right); allbad += !(made == 10 && right == 20); }
    fprintf(o, "done, %d failed\n", allbad); fclose(o); return allbad;
}
