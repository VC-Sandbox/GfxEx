/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * edgetest <d3d9 layer dll> <directory with the extracted ps20_*.bin, vs20_*.bin> [out.txt] - one plain colour of video in
 * several sizes, with and without a mask of several sizes, drawn with the program's own vertex shaders: the last pixels at
 * the right and bottom edges must have the colour of the middle. Finds texels read from outside a texture (gfxd3d9.c
 * coords_inset). Run it under an exe name listed in GfxEx\D3D9 "Programs".
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
typedef IDirect3D9 *(WINAPI *T_C9)(UINT);
static const float M601[3][4] = { { 1.164f, 0.0f, 1.596f, 0 }, { 1.164f, -0.391f, -0.813f, 0 }, { 1.164f, 2.017f, 0.0f, 0 } };
static IDirect3DDevice9 *dev; static FILE *o;
static IDirect3DTexture9 *pl(UINT w, UINT h, BYTE v)
{
    IDirect3DTexture9 *t = NULL, *s = NULL; D3DLOCKED_RECT l; UINT y; IDirect3DSurface9 *a, *b;
    if (FAILED(IDirect3DDevice9_CreateTexture(dev, w, h, 1, 0, D3DFMT_A8, D3DPOOL_DEFAULT, &t, NULL)) || FAILED(IDirect3DDevice9_CreateTexture(dev, w, h, 1, 0, D3DFMT_A8, D3DPOOL_SYSTEMMEM, &s, NULL))) return NULL;
    IDirect3DTexture9_LockRect(s, 0, &l, NULL, 0); for (y = 0; y < h; y++) memset((BYTE *)l.pBits + y * l.Pitch, v, w); IDirect3DTexture9_UnlockRect(s, 0);
    IDirect3DTexture9_GetSurfaceLevel(s, 0, &a); IDirect3DTexture9_GetSurfaceLevel(t, 0, &b); IDirect3DDevice9_UpdateSurface(dev, a, NULL, b, NULL); IDirect3DSurface9_Release(a); IDirect3DSurface9_Release(b); IDirect3DTexture9_Release(s); return t;
}
int main(int argc, char **argv)
{
    int fails = 0;
    static const UINT YS[][2] = { { 256, 144 }, { 232, 144 }, { 426, 240 }, { 640, 360 }, { 854, 480 }, { 1280, 720 }, { 512, 288 } }, MS[][2] = { { 0, 0 }, { 200, 130 }, { 838, 471 }, { 920, 518 } };
    HMODULE m = argc > 2 ? LoadLibraryA(argv[1]) : NULL; IDirect3D9 *d3 = m ? ((T_C9)(void *)GetProcAddress(m, "Direct3DCreate9"))(D3D_SDK_VERSION) : NULL; D3DPRESENT_PARAMETERS pp; HWND w; IDirect3DPixelShader9 *ps[2]; IDirect3DVertexShader9 *vs[2]; int i, k, y, mi, c; IDirect3DTexture9 *rt; IDirect3DSurface9 *rts, *sys; static DWORD code[1024]; static const char *F[4] = { "ps20_03a3d20c.bin", "ps20_03a3defc.bin", "vs20_03a3ca74.bin", "vs20_03a3d4ec.bin" };
    static const float uq[4][4] = { { 0, 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 1, 1, 0, 1 } }, one[4] = { 1, 0, 0, 0 };
    if (!d3 || !(o = fopen(argc > 3 ? argv[3] : "edgetest.txt", "w"))) return 2;
    w = CreateWindowA("STATIC", "edge", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL); memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.hDeviceWindow = w; pp.BackBufferWidth = pp.BackBufferHeight = 64;
    if (FAILED(IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "no device\ndone\n"); return 1; }
    for (i = 0; i < 4; i++) { char p[260]; FILE *f; wsprintfA(p, "%s\\%s", argv[2], F[i]); if (!(f = fopen(p, "rb"))) { fprintf(o, "no %s\ndone\n", p); return 1; } fread(code, 1, sizeof code, f); fclose(f); if (i < 2) IDirect3DDevice9_CreatePixelShader(dev, code, &ps[i]); else IDirect3DDevice9_CreateVertexShader(dev, code, &vs[i - 2]); }
    IDirect3DDevice9_CreateTexture(dev, 1024, 512, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL); IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rts); IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 1024, 512, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
    IDirect3DDevice9_SetRenderTarget(dev, 0, rts); IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE); IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZW);
    for (k = 0; k < 4; k++) { IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR); }
    for (mi = 0; mi < 4; mi++) for (y = 0; y < 7; y++) for (c = 0; c < 2; c++) {     /* c: what lies around the textures in memory, 0 or 255 */
        UINT W = YS[y][0], H = YS[y][1]; IDirect3DTexture9 *t[4], *junk[6]; float C[12][4]; D3DLOCKED_RECT l; int n = 3; DWORD mid; char b[300] = "";
        for (k = 0; k < 6; k++) junk[k] = pl(W >> (k > 1), H >> (k > 1), c ? 255 : 0);                 /* leave a known value in the memory around */
        t[0] = pl(W, H, 180); t[1] = pl(W / 2, H / 2, 128); t[2] = pl(W / 2, H / 2, 128); if (mi) t[n++] = pl(MS[mi][0], MS[mi][1], 255);
        for (k = 0; k < 4; k++) IDirect3DDevice9_SetTexture(dev, k, k < n ? (IDirect3DBaseTexture9 *)t[k] : NULL);
        memset(C, 0, sizeof C); for (k = 0; k < 4; k++) C[k][k] = 1;
        C[4][0] = 2.f / 1024; C[5][1] = -2.f / 512; C[6][2] = 1; C[7][0] = -1; C[7][1] = 1; C[7][3] = 1; C[9][2] = C[9][3] = 1; C[10][0] = 20; C[10][1] = 10; C[10][2] = 838; C[10][3] = 471; C[11][0] = 20; C[11][1] = 10; C[11][2] = 838; C[11][3] = 471;
        IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, &C[0][0], 12); IDirect3DDevice9_SetVertexShader(dev, vs[mi != 0]); IDirect3DDevice9_SetPixelShader(dev, ps[mi != 0]); IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, one, 1); IDirect3DDevice9_SetPixelShaderConstantF(dev, 1, &M601[0][0], 3);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF404040, 1, 0); IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, uq, 16); IDirect3DDevice9_EndScene(dev);
        IDirect3DDevice9_GetRenderTargetData(dev, rts, sys); IDirect3DSurface9_LockRect(sys, &l, NULL, D3DLOCK_READONLY); mid = ((DWORD *)((BYTE *)l.pBits + 240 * l.Pitch))[400] & 0xFFFFFF;
#define PX(x, y) (((DWORD *)((BYTE *)l.pBits + (y) * l.Pitch))[x] & 0xFFFFFF)
        for (k = 853; k <= 857; k++) sprintf(b + strlen(b), " %06lx", PX(k, 240)); strcat(b, " | bottom"); for (k = 476; k <= 480; k++) sprintf(b + strlen(b), " %06lx", PX(400, k)); sprintf(b + strlen(b), " | left %06lx top %06lx", PX(20, 240), PX(400, 10));
        {   int bad = 0; for (k = 853; k <= 857; k++) if (abs((int)(PX(k, 240) >> 16 & 255) - (int)(mid >> 16 & 255)) > 10 || abs((int)(PX(k, 240) >> 8 & 255) - (int)(mid >> 8 & 255)) > 10) bad = 1; for (k = 476; k <= 480; k++) if (abs((int)(PX(400, k) >> 16 & 255) - (int)(mid >> 16 & 255)) > 10 || abs((int)(PX(400, k) >> 8 & 255) - (int)(mid >> 8 & 255)) > 10) bad = 1;
            fails += bad; fprintf(o, "%s Y %4ux%-3u mask %3ux%-3u junk %d: mid %06lx right%s\n", bad ? "FAIL" : "PASS", W, H, MS[mi][0], MS[mi][1], c ? 255 : 0, mid, b); }
        IDirect3DSurface9_UnlockRect(sys); fflush(o);
        for (k = 0; k < 4; k++) IDirect3DDevice9_SetTexture(dev, k, NULL); for (k = 0; k < n; k++) IDirect3DTexture9_Release(t[k]); for (k = 0; k < 6; k++) if (junk[k]) IDirect3DTexture9_Release(junk[k]); }
    fprintf(o, "done, %d failed\n", fails); fclose(o); return fails;
}
