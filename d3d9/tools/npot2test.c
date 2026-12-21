/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * npot2test [out.txt] - two textures of different sizes in one ps_1_4 draw, each with its own coordinate register
 * (texld r0, t0 / texld r1, t1), each holding a horizontal gradient (texel x = x*255/(w-1)), L8, point filtering.
 * The output's red = stage 0's value, alpha = stage 1's; read back at 8 positions across the full width.
 * For each pair of sizes the report gives, per stage, the texel each position came from (expected: the position).
 * Found with yuvtest on a Radeon 9000 (Windows 98): a 640x360 plane beside 320x180 planes read wrongly past x ~ 0.5.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

typedef struct XB { struct XBV *v; } XB;
typedef struct XBV { void *qi, *ar; ULONG (WINAPI *Release)(XB *); void *(WINAPI *Ptr)(XB *); DWORD (WINAPI *Size)(XB *); } XBV;
typedef HRESULT (WINAPI *T_ASM)(LPCSTR, UINT, const void *, void *, DWORD, XB **, XB **);
typedef struct { float x, y, z, rhw, u0, v0, u1, v1, u2, v2; } VTX;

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
    FILE *o = fopen(argc > 1 ? argv[1] : "npot2test.txt", "w"); IDirect3D9 *d3; IDirect3DDevice9 *dev; D3DPRESENT_PARAMETERS pp; HWND w; HRESULT hr;
    T_ASM as = NULL; int i, k; XB *b = NULL, *e = NULL; IDirect3DPixelShader9 *ps = NULL;
    /* last column: 1 = SetTexture in reverse order (2,1,0), 2 = linear filter, 4 = stage 1 POINT/stage 0 linear, 8 = textures 2,1 bound before shader */
    static const UINT S[][7] = { { 640, 360, 320, 180, 320, 180, 0 }, { 640, 360, 640, 360, 320, 180, 0 }, { 640, 360, 320, 180, 640, 360, 0 },
                                 { 320, 180, 640, 360, 320, 180, 0 }, { 320, 180, 640, 360, 640, 360, 0 }, { 640, 360, 320, 180, 320, 180, 1 },
                                 { 640, 360, 320, 180, 320, 180, 2 }, { 640, 360, 320, 180, 320, 180, 8 }, { 640, 360, 320, 360, 320, 360, 0 },
                                 { 640, 360, 640, 180, 640, 180, 0 }, { 640, 360, 512, 256, 512, 256, 0 }, { 512, 256, 320, 180, 320, 180, 0 } };
    const char *src = "ps_1_4\ntexld r0, t0\ntexld r1, t1\ntexld r2, t2\nmov r3.r, r0.b\nmov r3.g, r1.b\nmov r3.b, r2.b\nmov r0.rgb, r3\n+mov r0.a, r3.b\n";
    {   static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_24.dll" };
        for (i = 0; i < 4 && !as; i++) { HMODULE m = LoadLibraryA(n[i]); if (m) as = (T_ASM)(void *)GetProcAddress(m, "D3DXAssembleShader"); } }
    if (!o || !as || !(d3 = Direct3DCreate9(D3D_SDK_VERSION))) return 2;
    w = CreateWindowA("STATIC", "npot2test", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof pp); pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.BackBufferFormat = D3DFMT_UNKNOWN; pp.hDeviceWindow = w;
    pp.BackBufferWidth = 64; pp.BackBufferHeight = 64;
    if (FAILED(hr = IDirect3D9_CreateDevice(d3, 0, D3DDEVTYPE_HAL, w, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev))) { fprintf(o, "CreateDevice %08lx\n", hr); return 3; }
    if (FAILED(as(src, lstrlenA(src), NULL, NULL, 0, &b, &e)) || FAILED(IDirect3DDevice9_CreatePixelShader(dev, (DWORD *)b->v->Ptr(b), &ps))) { fprintf(o, "shader failed\n"); return 4; }
    for (i = 0; i < (int)(sizeof(S) / sizeof(S[0])); i++) {
        IDirect3DTexture9 *t0 = grad(dev, S[i][0], S[i][1]), *t1 = grad(dev, S[i][2], S[i][3]), *t2 = grad(dev, S[i][4], S[i][5]), *rt = NULL; IDirect3DSurface9 *rs = NULL, *sys = NULL;
        UINT rw = 640, rh = 32; D3DLOCKED_RECT lr;
        VTX q[4] = { { -0.5f, -0.5f, 0, 1, 0, 0, 0, 0, 0, 0 }, { rw - 0.5f, -0.5f, 0, 1, 1, 0, 1, 0, 1, 0 }, { -0.5f, rh - 0.5f, 0, 1, 0, 1, 0, 1, 0, 1 }, { rw - 0.5f, rh - 0.5f, 0, 1, 1, 1, 1, 1, 1, 1 } };
        IDirect3DDevice9_CreateTexture(dev, rw, rh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt, NULL);
        IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rs);
        IDirect3DDevice9_CreateOffscreenPlainSurface(dev, rw, rh, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
        IDirect3DDevice9_SetRenderTarget(dev, 0, rs);
        for (k = 0; k < 3; k++) {
            DWORD fl = (S[i][6] & 2) ? D3DTEXF_LINEAR : D3DTEXF_POINT;
            IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MINFILTER, fl); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_MAGFILTER, fl);
            IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, k, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        }
        IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
        IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX3);
        if (S[i][6] & 8) { IDirect3DDevice9_SetTexture(dev, 2, (IDirect3DBaseTexture9 *)t2); IDirect3DDevice9_SetTexture(dev, 1, (IDirect3DBaseTexture9 *)t1); }
        IDirect3DDevice9_SetPixelShader(dev, ps);
        if (S[i][6] & 1) { IDirect3DDevice9_SetTexture(dev, 2, (IDirect3DBaseTexture9 *)t2); IDirect3DDevice9_SetTexture(dev, 1, (IDirect3DBaseTexture9 *)t1); IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t0); }
        else { IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t0); IDirect3DDevice9_SetTexture(dev, 1, (IDirect3DBaseTexture9 *)t1);
               IDirect3DDevice9_SetTexture(dev, 2, (IDirect3DBaseTexture9 *)t2); }
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
        IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(VTX)); IDirect3DDevice9_EndScene(dev);
        IDirect3DDevice9_GetRenderTargetData(dev, rs, sys);
        fprintf(o, "stage0 %ux%u + stage1 %ux%u + stage2 %ux%u  mode %u\n", S[i][0], S[i][1], S[i][2], S[i][3], S[i][4], S[i][5], S[i][6]);
        if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
            int st, ok;
            for (st = 0; st < 3; st++) {
                UINT tw = S[i][2 * st]; ok = 1;
                fprintf(o, "  stage %d (w %u):", st, tw);
                for (k = 0; k < 8; k++) {
                    UINT px = rw * (2 * k + 1) / 16; DWORD v = ((DWORD *)((BYTE *)lr.pBits + 16 * lr.Pitch))[px];
                    int got = st == 0 ? (int)((v >> 16) & 255) : st == 1 ? (int)((v >> 8) & 255) : (int)(v & 255);
                    int want = (int)((px * tw / rw) * 255 / (tw - 1)), from = (got * (int)(tw - 1) + 127) / 255, exp = (int)(px * tw / rw);
                    if (abs(got - want) > 4) ok = 0;
                    fprintf(o, " %d/%d", exp, from);
                }
                fprintf(o, "  %s\n", ok ? "ok" : "WRONG");
            }
            IDirect3DSurface9_UnlockRect(sys);
        }
        IDirect3DDevice9_SetTexture(dev, 0, NULL); IDirect3DDevice9_SetTexture(dev, 1, NULL); IDirect3DDevice9_SetTexture(dev, 2, NULL); IDirect3DTexture9_Release(t2);
        IDirect3DSurface9_Release(sys); IDirect3DSurface9_Release(rs); IDirect3DTexture9_Release(rt);
        IDirect3DTexture9_Release(t0); IDirect3DTexture9_Release(t1);
    }
    fclose(o);
    return 0;
}
