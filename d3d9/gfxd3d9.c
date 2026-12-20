/*
 * gfxd3d9.c - GfxEx Direct3D 9 layer, stage 1 ("observe").
 *
 * A d3d9.dll stand-in with its own module name (gfxd3d9.dll). On Windows 98 + KernelEx-NG it is loaded instead of
 * SYSTEM\d3d9.dll when HKLM\Software\KernelEx\KexNG "D3D9Layer" names it (modern programs only). It loads the real
 * SYSTEM\D3D9.DLL itself and forwards everything, except:
 *   - IDirect3D9/IDirect3DDevice9::GetDeviceCaps (HAL): vertex and pixel shader 2.0 (Mypal 78's Direct3D 9
 *     compositor requires both; a Radeon 9000's driver has 1.1 / 1.4);
 *   - IDirect3D9::CreateDevice: software vertex processing instead of hardware/mixed (vs_2_0 then runs in the
 *     DirectX runtime on the CPU);
 *   - CreateVertexShader / CreatePixelShader: logged with their bytecode and, when d3dx9_31.dll (or older) is
 *     installed, a disassembly. Stage 1 still passes ps_2_0 to the real runtime, which refuses it on ps_1_4 hardware:
 *     the log is the list stage 2 has to translate.
 * Log: GFXEX_D3D9.LOG next to this DLL. Imports: KERNEL32, USER32 (wvsprintfA) only.
 */
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <initguid.h>   /* IID_IDirect3D9 etc. defined here: no import of d3d9.lib (the real d3d9.dll) */
#include <d3d9.h>

static int same_iid(REFIID a, REFIID b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

typedef struct GD3D9 { const IDirect3D9Vtbl *lpVtbl; IDirect3D9 *real; LONG ref; } GD3D9;
#define NPSMAP 64
#define NVAR 16                     /* stand-in patterns of stages 0..3 */
typedef struct { IDirect3DPixelShader9 *ps; unsigned flags; int entry; IDirect3DPixelShader9 *var[NVAR]; } PSMAP;
#define NSUB 256                    /* textures created as L8 for A8 */
#define NSTAGE 8                    /* texture stages the layer moves */
#define NSAMP 14                    /* sampler state types 1..13 (D3DSAMP_ADDRESSU..D3DSAMP_DMAPOFFSET) */
typedef struct GDEV9 {
    const IDirect3DDevice9Vtbl *lpVtbl; IDirect3DDevice9 *real; LONG ref; GD3D9 *d3d;
    DWORD real_ps;                  /* the hardware's pixel shader version (low word), from the real caps */
    CRITICAL_SECTION cs;            /* the device may be used from several threads (D3DCREATE_MULTITHREADED) */
    float pc[32][4];                /* the program's pixel shader constants c0..c31 (shadow) */
    unsigned cur;                   /* flags of the bound pixel shader (gecko_ps14.h) */
    PSMAP map[NPSMAP]; int nmap;    /* pixel shaders created through us and their flags */
    int a8_ok;                      /* 1 = the card has A8 textures; 0 = A8 requests get L8 stand-ins */
    void *sub[NSUB]; int nsub;      /* textures that are L8 stand-ins for A8 */
    unsigned l8stages;              /* bit n: stage n holds a stand-in (stages 0..3) */
    PSMAP *curmap;                  /* map entry of the bound translated shader, or NULL */
    IDirect3DPixelShader9 *bound;   /* the variant last given to the real device */
    /* texture stages 0..7 on ps_1_4 hardware (gecko_ps14.h "Texture stages"): the program's bindings and sampler
     * states, and what the hardware stages hold; the program's are put on the hardware stages at each draw */
    int stages_on;                  /* 1 = this device moves stages (hardware without shader 2.0) */
    int dirty;                      /* program state or the bound shader changed since the last draw */
    IDirect3DBaseTexture9 *ltex[NSTAGE];        /* the program's textures (one reference held each) */
    IDirect3DBaseTexture9 *ptex[NSTAGE];        /* on the hardware stages (referenced by the real device) */
    DWORD lsamp[NSTAGE][NSAMP], psamp[NSTAGE][NSAMP];
} GDEV9;
#include "gecko_ps14.h"

#include "d3d9_fwd.h"

/* ------------------------------------------------------------------ log */
static CRITICAL_SECTION g_lcs; static HANDLE g_log = INVALID_HANDLE_VALUE; static HMODULE g_self, g_real;
static void lputs(const char *s)
{
    DWORD w;
    if (g_log == INVALID_HANDLE_VALUE) return;
    EnterCriticalSection(&g_lcs);
    WriteFile(g_log, s, lstrlenA(s), &w, NULL);
    LeaveCriticalSection(&g_lcs);
}
static void lprintf(const char *f, ...)
{
    char b[1024]; va_list a;
    va_start(a, f); wvsprintfA(b, f, a); va_end(a);
    lputs(b);
}
static void log_open(void)
{
    char p[MAX_PATH], *s = NULL, *c; SYSTEMTIME t; char exe[MAX_PATH];
    if (!GetModuleFileNameA(g_self, p, MAX_PATH - 20)) return;
    for (c = p; *c; c++) if (*c == '\\') s = c;
    if (!s) return;
    lstrcpyA(s + 1, "GFXEX_D3D9.LOG");
    g_log = CreateFileA(p, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (g_log == INVALID_HANDLE_VALUE) return;
    SetFilePointer(g_log, 0, NULL, FILE_END);
    GetLocalTime(&t); GetModuleFileNameA(NULL, exe, MAX_PATH);
    lprintf("\r\n##### GfxEx d3d9 stage 1, process %08lx %04d-%02d-%02d %02d:%02d:%02d  %s\r\n",
            GetCurrentProcessId(), t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, exe);
}

/* ------------------------------------------------------------------ the real d3d9.dll */
typedef IDirect3D9 *(WINAPI *T_C9)(UINT);
static FARPROC real_proc(const char *n)
{
    if (!g_real) {
        char p[MAX_PATH]; UINT n2 = GetSystemDirectoryA(p, MAX_PATH - 12); HMODULE m;
        if (!n2 || n2 >= MAX_PATH - 12) return NULL;
        lstrcatA(p, "\\D3D9.DLL");
        EnterCriticalSection(&g_lcs);
        if (!g_real) {
            m = LoadLibraryA(p);
            if (m == g_self) {           /* a loader redirected SYSTEM\D3D9.DLL back to this layer: refuse, no recursion */
                FreeLibrary(m); LeaveCriticalSection(&g_lcs);
                lprintf("ERROR: loading %s returned this layer itself - no real Direct3D 9\r\n", p);
                return NULL;
            }
            g_real = m;                  /* published only once known not to be this layer */
            if (m) lprintf("real d3d9: %s -> %08lx\r\n", p, (DWORD)(ULONG_PTR)m);
        }
        LeaveCriticalSection(&g_lcs);
    }
    return g_real ? GetProcAddress(g_real, n) : NULL;
}

/* ------------------------------------------------------------------ caps */
static void patch_caps(D3DCAPS9 *c, const char *who)
{
    DWORD vs = c->VertexShaderVersion, ps = c->PixelShaderVersion;
    if (c->DeviceType != D3DDEVTYPE_HAL) return;
    if ((c->VertexShaderVersion & 0xFFFF) < 0x0200) {
        c->VertexShaderVersion = D3DVS_VERSION(2, 0);
        if (c->MaxVertexShaderConst < 256) c->MaxVertexShaderConst = 256;
        c->VS20Caps.Caps = 0; c->VS20Caps.DynamicFlowControlDepth = 0;
        c->VS20Caps.NumTemps = 12; c->VS20Caps.StaticFlowControlDepth = 1;
        if (c->MaxVShaderInstructionsExecuted < 65535) c->MaxVShaderInstructionsExecuted = 65535;
    }
    if ((c->PixelShaderVersion & 0xFFFF) < 0x0200) {
        c->PixelShaderVersion = D3DPS_VERSION(2, 0);
        c->PS20Caps.Caps = 0; c->PS20Caps.DynamicFlowControlDepth = 0; c->PS20Caps.NumTemps = 12;
        c->PS20Caps.StaticFlowControlDepth = 0; c->PS20Caps.NumInstructionSlots = 96;
        if (c->MaxPShaderInstructionsExecuted < 96) c->MaxPShaderInstructionsExecuted = 96;
    }
    {   static LONG once; if (!InterlockedExchange(&once, 1))
        lprintf("%s GetDeviceCaps: VS %04lx -> %04lx, PS %04lx -> %04lx%s\r\n", who, vs & 0xFFFF,
                c->VertexShaderVersion & 0xFFFF, ps & 0xFFFF, c->PixelShaderVersion & 0xFFFF,
                (vs != c->VertexShaderVersion || ps != c->PixelShaderVersion) ? " (raised to 2.0)" : " (unchanged: already 2.0 or higher)"); }
}

/* ------------------------------------------------------------------ shader log */
typedef struct XBUF { struct XBUFV *v; } XBUF;
typedef struct XBUFV {
    HRESULT (WINAPI *QueryInterface)(XBUF *, REFIID, void **); ULONG (WINAPI *AddRef)(XBUF *);
    ULONG (WINAPI *Release)(XBUF *); void *(WINAPI *GetBufferPointer)(XBUF *); DWORD (WINAPI *GetBufferSize)(XBUF *);
} XBUFV;
typedef HRESULT (WINAPI *T_DIS)(const DWORD *, BOOL, LPCSTR, XBUF **);
static T_DIS disasm(void)
{
    static T_DIS f; static LONG tried; static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_28.dll", "d3dx9_27.dll", "d3dx9_26.dll", "d3dx9_25.dll", "d3dx9_24.dll" };
    int i;
    if (!InterlockedExchange(&tried, 1))
        for (i = 0; i < (int)(sizeof(n) / sizeof(n[0])) && !f; i++) {
            HMODULE m = LoadLibraryA(n[i]);
            if (m && !(f = (T_DIS)(void *)GetProcAddress(m, "D3DXDisassembleShader"))) FreeLibrary(m);
            if (f) lprintf("disassembler: %s\r\n", n[i]);
        }
    return f;
}
/* Tokens up to and including D3DSIO_END (0x0000FFFF), or 0 if the stream cannot be walked safely. Instructions are
 * stepped over as a whole: shader model 2+ tokens carry their operand count (bits 24-27); in 1.x streams operand
 * tokens have bit 31 set, except def's four constants (opcode 0x51). Comments (0xFFFE) carry their length. Without
 * this, a def constant that happens to look like a comment header sent the walk far past the shader. */
static DWORD shader_len(const DWORD *t)
{
    DWORD n = 1, major;
    if (!t || IsBadReadPtr(t, 4)) return 0;
    major = (t[0] >> 8) & 0xFF;
    while (n < 16384) {
        DWORD tok, op;
        if (IsBadReadPtr(t + n, 4)) return 0;
        tok = t[n]; op = tok & 0xFFFF;
        if (tok == 0x0000FFFF) return IsBadReadPtr(t, (n + 1) * 4) ? 0 : n + 1;
        if (op == 0xFFFE) { n += 1 + ((tok >> 16) & 0x7FFF); continue; }        /* comment block */
        if (major >= 2) { n += 1 + ((tok >> 24) & 0x0F); continue; }           /* SM2+: length in the token */
        if (op == 0x51) { n += 6; continue; }                                    /* 1.x def: dest + 4 constants */
        n++;
        while (n < 16384 && !IsBadReadPtr(t + n, 4) && (t[n] & 0x80000000)) n++; /* 1.x operands */
    }
    return 0;
}
static DWORD shader_hash(const DWORD *t, DWORD n)
{
    DWORD h = 2166136261UL, i;
    for (i = 0; i < n; i++) h = (h ^ t[i]) * 16777619UL;
    return h;
}

/* ps_1_4 text -> token stream, with D3DX's assembler (DirectX 9.0c installs d3dx9_24..31 on Windows 98).
 * Cached per table entry: assembled once per process. */
typedef HRESULT (WINAPI *T_ASM)(LPCSTR, UINT, const void *, void *, DWORD, XBUF **, XBUF **);
static T_ASM assembler(void)
{
    static T_ASM f; static LONG tried; static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_28.dll", "d3dx9_27.dll", "d3dx9_26.dll", "d3dx9_25.dll", "d3dx9_24.dll" };
    int i;
    if (!InterlockedExchange(&tried, 1))
        for (i = 0; i < (int)(sizeof(n) / sizeof(n[0])) && !f; i++) {
            HMODULE m = LoadLibraryA(n[i]);
            if (m && !(f = (T_ASM)(void *)GetProcAddress(m, "D3DXAssembleShader"))) FreeLibrary(m);
            if (f) lprintf("assembler: %s\r\n", n[i]);
        }
    return f;
}
/* stages whose "%An" placeholder the shader uses */
static unsigned ps14_uses(int i)
{
    const char *a = GECKO_PS14[i].asm14; unsigned u = 0;
    for (; *a; a++) if (a[0] == '%' && a[1] == 'A' && a[2] >= '0' && a[2] <= '3') u |= 1u << (a[2] - '0');
    return u;
}
static DWORD *g_ps14_code[GECKO_PS14_COUNT][NVAR];
/* the ps_1_4 token stream of entry i for stand-in pattern v (bit n: stage n is an L8 stand-in -> ".b") */
static const DWORD *ps14_code(int i, unsigned v)
{
    T_ASM a; XBUF *b = NULL, *err = NULL; HRESULT hr; DWORD *c; char src[2048]; const char *p; char *q = src;
    if (g_ps14_code[i][v]) return g_ps14_code[i][v];
    if (!(a = assembler())) { lputs("ps_1_4: no D3DXAssembleShader (d3dx9_24..31 missing)\r\n"); return NULL; }
    for (p = GECKO_PS14[i].asm14; *p && q < src + sizeof(src) - 4; p++) {
        if (p[0] == '%' && p[1] == 'A' && p[2] >= '0' && p[2] <= '3') {
            *q++ = '.'; *q++ = (v & (1u << (p[2] - '0'))) ? 'b' : 'a'; p += 2;
        } else *q++ = *p;
    }
    *q = 0;
    hr = a(src, (UINT)lstrlenA(src), NULL, NULL, 0, &b, &err);
    if (FAILED(hr) || !b) {
        lprintf("ps_1_4 %s (stand-ins %x): assembly failed hr %08lx: ", GECKO_PS14[i].name, v, (DWORD)hr);
        if (err) { lputs((const char *)err->v->GetBufferPointer(err)); err->v->Release(err); }
        lputs("\r\n"); if (b) b->v->Release(b);
        return NULL;
    }
    if (err) err->v->Release(err);
    if ((c = (DWORD *)HeapAlloc(GetProcessHeap(), 0, b->v->GetBufferSize(b))) != NULL) {
        {   const DWORD *src2 = (const DWORD *)b->v->GetBufferPointer(b); DWORD k, nw = b->v->GetBufferSize(b) / 4;
            for (k = 0; k < nw; k++) c[k] = src2[k]; }                      /* no memcpy: no C runtime import */
        if (InterlockedCompareExchangePointer((PVOID *)&g_ps14_code[i][v], c, NULL) != NULL) HeapFree(GetProcessHeap(), 0, c);
    }
    b->v->Release(b);
    return g_ps14_code[i][v];
}

static void log_shader(const char *kind, const DWORD *t, HRESULT hr)
{
    static LONG count; DWORD n = shader_len(t), h = 2166136261UL, i; T_DIS d; LONG k = InterlockedIncrement(&count);
    char line[128];
    for (i = 0; i < n; i++) h = (h ^ t[i]) * 16777619UL;
    lprintf("\r\n--- %s #%ld: version %08lx, %lu tokens, hash %08lx -> hr %08lx\r\n", kind, k, n ? t[0] : 0, n, h, (DWORD)hr);
    if (!n) { lputs("  (token stream could not be walked - not dumped)\r\n"); return; }
    if (k > 200) return;                                               /* enough */
    for (i = 0; i < n; i += 8) {
        DWORD j; char *p = line; p += wsprintfA(p, "  %04lx:", i);
        for (j = i; j < n && j < i + 8; j++) p += wsprintfA(p, " %08lx", t[j]);
        lstrcatA(line, "\r\n"); lputs(line);
    }
    if ((d = disasm()) != NULL) {
        XBUF *b = NULL;
        if (SUCCEEDED(d(t, FALSE, NULL, &b)) && b) {
            const char *s = (const char *)b->v->GetBufferPointer(b); DWORD sz = b->v->GetBufferSize(b), w;
            if (s && sz) { EnterCriticalSection(&g_lcs); WriteFile(g_log, s, lstrlenA(s) < (int)sz ? lstrlenA(s) : sz, &w, NULL); LeaveCriticalSection(&g_lcs); }
            b->v->Release(b);
        }
    }
}

/* ------------------------------------------------------------------ IDirect3D9 */
static HRESULT STDMETHODCALLTYPE D9_QueryInterface(GD3D9 *This, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same_iid(riid, &IID_IUnknown) || same_iid(riid, &IID_IDirect3D9)) { *ppv = This; InterlockedIncrement(&This->ref); return S_OK; }
    return This->real->lpVtbl->QueryInterface(This->real, riid, ppv);
}
static ULONG STDMETHODCALLTYPE D9_AddRef(GD3D9 *This) { return (ULONG)InterlockedIncrement(&This->ref); }
static ULONG STDMETHODCALLTYPE D9_Release(GD3D9 *This)
{
    LONG r = InterlockedDecrement(&This->ref);
    if (!r) { This->real->lpVtbl->Release(This->real); HeapFree(GetProcessHeap(), 0, This); }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE D9_GetDeviceCaps(GD3D9 *This, UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS9 *pCaps)
{
    HRESULT hr = This->real->lpVtbl->GetDeviceCaps(This->real, Adapter, DeviceType, pCaps);
    if (SUCCEEDED(hr) && pCaps) patch_caps(pCaps, "IDirect3D9");
    return hr;
}
static HRESULT STDMETHODCALLTYPE D9_CheckDeviceFormat(GD3D9 *This, UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat,
    DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat)
{
    HRESULT hr = This->real->lpVtbl->CheckDeviceFormat(This->real, Adapter, DeviceType, AdapterFormat, Usage, RType, CheckFormat);
    if (FAILED(hr) && CheckFormat == D3DFMT_A8 && RType == D3DRTYPE_TEXTURE && !(Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) &&
        SUCCEEDED(This->real->lpVtbl->CheckDeviceFormat(This->real, Adapter, DeviceType, AdapterFormat, Usage, RType, D3DFMT_L8)))
        hr = D3D_OK;                 /* the device makes L8 stand-ins (DV_CreateTexture) */
    return hr;
}
static HRESULT STDMETHODCALLTYPE D9_CreateDevice(GD3D9 *This, UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow,
    DWORD BehaviorFlags, D3DPRESENT_PARAMETERS *pPresentationParameters, IDirect3DDevice9 **ppReturnedDeviceInterface)
{
    DWORD fl = BehaviorFlags; HRESULT hr; IDirect3DDevice9 *d = NULL; GDEV9 *w;
    if (!ppReturnedDeviceInterface) return D3DERR_INVALIDCALL;
    *ppReturnedDeviceInterface = NULL;
    if (DeviceType == D3DDEVTYPE_HAL && (fl & (D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MIXED_VERTEXPROCESSING)))
        fl = (fl & ~(D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MIXED_VERTEXPROCESSING | D3DCREATE_PUREDEVICE)) | D3DCREATE_SOFTWARE_VERTEXPROCESSING;
    hr = This->real->lpVtbl->CreateDevice(This->real, Adapter, DeviceType, hFocusWindow, fl, pPresentationParameters, &d);
    lprintf("CreateDevice(adapter %u, type %u, flags %08lx -> %08lx, %lux%lu fmt %lu windowed %d) -> hr %08lx\r\n",
            Adapter, (UINT)DeviceType, BehaviorFlags, fl, pPresentationParameters ? pPresentationParameters->BackBufferWidth : 0,
            pPresentationParameters ? pPresentationParameters->BackBufferHeight : 0,
            pPresentationParameters ? (DWORD)pPresentationParameters->BackBufferFormat : 0,
            pPresentationParameters ? pPresentationParameters->Windowed : -1, (DWORD)hr);
    if (FAILED(hr) || !d) return hr;
    if (!(w = (GDEV9 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*w)))) { d->lpVtbl->Release(d); return E_OUTOFMEMORY; }
    w->lpVtbl = &DV_vtbl; w->real = d; w->ref = 1; w->d3d = This; InterlockedIncrement(&This->ref);
    InitializeCriticalSection(&w->cs);
    {   D3DCAPS9 c; if (SUCCEEDED(d->lpVtbl->GetDeviceCaps(d, &c))) w->real_ps = c.PixelShaderVersion & 0xFFFF; }
    {   D3DDISPLAYMODE dm;
        w->a8_ok = SUCCEEDED(This->real->lpVtbl->GetAdapterDisplayMode(This->real, Adapter, &dm)) &&
                   SUCCEEDED(This->real->lpVtbl->CheckDeviceFormat(This->real, Adapter, DeviceType, dm.Format, 0, D3DRTYPE_TEXTURE, D3DFMT_A8));
        if (!w->a8_ok) lputs("  device: no A8 textures - L8 stand-ins\r\n"); }
    if ((w->real_ps & 0xFFFF) < 0x0200) {
        int st, ty; w->stages_on = 1;
        for (st = 0; st < NSTAGE; st++) for (ty = 1; ty < NSAMP; ty++) {
            DWORD v = 0; d->lpVtbl->GetSamplerState(d, st, (D3DSAMPLERSTATETYPE)ty, &v); w->lsamp[st][ty] = w->psamp[st][ty] = v;
        }
    }
    lprintf("  device: real pixel shader version %04lx%s\r\n", w->real_ps, (w->real_ps & 0xFFFF) < 0x0200 ? " - ps_2_0 shaders get ps_1_4 versions" : "");
    *ppReturnedDeviceInterface = (IDirect3DDevice9 *)w;
    return hr;
}

/* ------------------------------------------------------------------ IDirect3DDevice9 */
static HRESULT STDMETHODCALLTYPE DV_QueryInterface(GDEV9 *This, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same_iid(riid, &IID_IUnknown) || same_iid(riid, &IID_IDirect3DDevice9)) { *ppv = This; InterlockedIncrement(&This->ref); return S_OK; }
    return This->real->lpVtbl->QueryInterface(This->real, riid, ppv);
}
static ULONG STDMETHODCALLTYPE DV_AddRef(GDEV9 *This) { return (ULONG)InterlockedIncrement(&This->ref); }
static ULONG STDMETHODCALLTYPE DV_Release(GDEV9 *This)
{
    LONG r = InterlockedDecrement(&This->ref);
    if (!r) {
        GD3D9 *d = This->d3d;
        int i, k;
        for (i = 0; i < This->nmap; i++) for (k = 1; k < NVAR; k++) if (This->map[i].var[k]) This->map[i].var[k]->lpVtbl->Release(This->map[i].var[k]);
        for (i = 0; i < NSTAGE; i++) if (This->ltex[i]) This->ltex[i]->lpVtbl->Release(This->ltex[i]);
        This->real->lpVtbl->Release(This->real); DeleteCriticalSection(&This->cs); HeapFree(GetProcessHeap(), 0, This);
        if (d) D9_Release(d);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE DV_GetDirect3D(GDEV9 *This, IDirect3D9 **ppD3D9)
{
    if (!ppD3D9) return D3DERR_INVALIDCALL;
    InterlockedIncrement(&This->d3d->ref); *ppD3D9 = (IDirect3D9 *)This->d3d;
    return D3D_OK;
}
static HRESULT STDMETHODCALLTYPE DV_GetDeviceCaps(GDEV9 *This, D3DCAPS9 *pCaps)
{
    HRESULT hr = This->real->lpVtbl->GetDeviceCaps(This->real, pCaps);
    if (SUCCEEDED(hr) && pCaps) patch_caps(pCaps, "IDirect3DDevice9");
    return hr;
}
/* vs_2_x token stream for the ps_1_4 translations (gecko_ps14.h "Texture stages"): the driver scales non-power-of-two
 * texture coordinates per coordinate register, so every texture stage needs its own: the mask's oT1 becomes oT4, and
 * every write to oT0 is repeated to oT1..oT3. Destination register type 6 = D3DSPR_TEXCRDOUT (vs_2_x output oTn).
 * Returns a HeapAlloc'd copy, or NULL (then the program's own stream is used). */
static DWORD *vs_remap(const DWORD *t, DWORD n)
{
    DWORD *o, i = 1, k = 1, len, extra = 0;
    if (!n || ((t[0] >> 16) != 0xFFFE) || ((t[0] >> 8) & 0xFF) != 2) return NULL;
    while (i < n - 1) {                                     /* count oT0 writes */
        DWORD tok = t[i], op = tok & 0xFFFF;
        if (op == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        len = (tok >> 24) & 0x0F;
        if (len && op != 0x1F && op != 0x51 && op != 0x52 && op != 0x53 && i + 1 < n) {
            DWORD d = t[i + 1], type = ((d >> 28) & 7) | ((d >> 8) & 0x18);
            if (type == 6 && (d & 0x7FF) == 0) extra += 3 * (1 + len);
        }
        i += 1 + len;
    }
    if (!(o = (DWORD *)HeapAlloc(GetProcessHeap(), 0, (n + extra) * sizeof(DWORD)))) return NULL;
    o[0] = t[0]; i = 1;
    while (i < n - 1) {
        DWORD tok = t[i], op = tok & 0xFFFF, c;
        if (op == 0xFFFE) { len = (tok >> 16) & 0x7FFF; for (c = 0; c <= len; c++) o[k++] = t[i + c]; i += 1 + len; continue; }
        len = (tok >> 24) & 0x0F;
        for (c = 0; c <= len; c++) o[k++] = t[i + c];
        if (len && op != 0x1F && op != 0x51 && op != 0x52 && op != 0x53) {
            DWORD *d = &o[k - len], type = ((*d >> 28) & 7) | ((*d >> 8) & 0x18);
            if (type == 6 && (*d & 0x7FF) == 1) *d = (*d & ~0x7FFu) | 4;            /* mask coordinates: oT1 -> oT4 */
            else if (type == 6 && (*d & 0x7FF) == 0) {                                 /* oT0: also to oT1..oT3 */
                DWORD rep, base = k - len - 1;
                for (rep = 1; rep <= 3; rep++) { for (c = 0; c <= len; c++) o[k + c] = o[base + c]; o[k + 1] = (o[k + 1] & ~0x7FFu) | rep; k += len + 1; }
            }
        }
        i += 1 + len;
    }
    o[k++] = 0x0000FFFF;
    return o;
}
static HRESULT STDMETHODCALLTYPE DV_CreateVertexShader(GDEV9 *This, CONST DWORD *pFunction, IDirect3DVertexShader9 **ppShader)
{
    HRESULT hr; DWORD *m = NULL, n = shader_len(pFunction);
    if ((This->real_ps & 0xFFFF) < 0x0200 && n) m = vs_remap(pFunction, n);
    hr = This->real->lpVtbl->CreateVertexShader(This->real, m ? m : pFunction, ppShader);
    log_shader("vertex shader", pFunction, hr);
    if (m) { lprintf("  -> with texture coordinates per stage (oT0 copied to oT1..oT3, oT1 moved to oT4): hr %08lx\r\n", (DWORD)hr);
             log_shader("vertex shader (remapped)", m, hr); HeapFree(GetProcessHeap(), 0, m); }
    return hr;
}
static PSMAP *ps_note(GDEV9 *This, IDirect3DPixelShader9 *ps, unsigned flags, int entry)
{
    int i, k;
    EnterCriticalSection(&This->cs);
    for (i = 0; i < This->nmap; i++) if (This->map[i].ps == ps) break;   /* a released shader's address can come back */
    if (i == This->nmap) { if (This->nmap < NPSMAP) This->nmap++; else i = NPSMAP - 1; }
    for (k = 1; k < NVAR; k++) if (This->map[i].var[k]) { This->map[i].var[k]->lpVtbl->Release(This->map[i].var[k]); This->map[i].var[k] = NULL; }
    This->map[i].ps = ps; This->map[i].flags = flags; This->map[i].entry = entry; This->map[i].var[0] = ps;
    LeaveCriticalSection(&This->cs);
    return &This->map[i];
}
/* the variant of the bound translated shader for the current stand-in stages (cs held) */
static void ps_bind_variant(GDEV9 *This)
{
    PSMAP *m = This->curmap; unsigned v; IDirect3DPixelShader9 *ps;
    if (!m || m->entry < 0) return;
    v = This->l8stages & ps14_uses(m->entry);
    if (!(ps = m->var[v])) {
        const DWORD *c = ps14_code(m->entry, v);
        if (c && SUCCEEDED(This->real->lpVtbl->CreatePixelShader(This->real, c, &ps))) {
            m->var[v] = ps;
            lprintf("  ps_1_4 %s variant for L8 stand-ins on stages %x\r\n", GECKO_PS14[m->entry].name, v);
        } else ps = m->var[0];
    }
    if (ps != This->bound) { This->real->lpVtbl->SetPixelShader(This->real, ps); This->bound = ps; }
}
/* upload the program's c[start..start+count) to the hardware, as the bound shader needs it (cs held) */
static HRESULT ps_upload(GDEV9 *This, UINT start, UINT count)
{
    float t[8][4]; UINT i, end;
    if ((This->real_ps & 0xFFFF) >= 0x0200)
        return This->real->lpVtbl->SetPixelShaderConstantF(This->real, start, This->pc[start], count);
    if (start >= 8) return D3D_OK;                      /* ps_1_4 hardware has c0..c7; the translations use no more */
    end = start + count > 8 ? 8 : start + count;
    for (i = start; i < end; i++) {
        float k = ((This->cur & PS14_SCALE_C1_C3) && i >= 1 && i <= 3) ? 0.25f : 1.0f;
        t[i][0] = This->pc[i][0] * k; t[i][1] = This->pc[i][1] * k; t[i][2] = This->pc[i][2] * k; t[i][3] = This->pc[i][3] * k;
    }
    return This->real->lpVtbl->SetPixelShaderConstantF(This->real, start, t[start], end - start);
}
static HRESULT STDMETHODCALLTYPE DV_CreatePixelShader(GDEV9 *This, CONST DWORD *pFunction, IDirect3DPixelShader9 **ppShader)
{
    HRESULT hr = This->real->lpVtbl->CreatePixelShader(This->real, pFunction, ppShader);
    DWORD n = shader_len(pFunction), h = n ? shader_hash(pFunction, n) : 0; int i;
    log_shader("pixel shader", pFunction, hr);
    if (SUCCEEDED(hr)) { if (ppShader && *ppShader) ps_note(This, *ppShader, 0, -1); return hr; }
    if (!n || !ppShader) return hr;
    for (i = 0; i < (int)GECKO_PS14_COUNT; i++) if (GECKO_PS14[i].hash == h) break;
    if (i == (int)GECKO_PS14_COUNT) { lprintf("  no ps_1_4 version for hash %08lx\r\n", h); return hr; }
    {   const DWORD *c = ps14_code(i, 0); HRESULT h2;
        if (!c) return hr;
        h2 = This->real->lpVtbl->CreatePixelShader(This->real, c, ppShader);
        lprintf("  -> ps_1_4 %s: hr %08lx\r\n", GECKO_PS14[i].name, (DWORD)h2);
        if (FAILED(h2)) return hr;
        ps_note(This, *ppShader, GECKO_PS14[i].flags, i);
        return h2;
    }
}
static HRESULT STDMETHODCALLTYPE DV_SetPixelShader(GDEV9 *This, IDirect3DPixelShader9 *pShader)
{
    HRESULT hr = This->real->lpVtbl->SetPixelShader(This->real, pShader);
    unsigned f = 0; int i; PSMAP *m = NULL;
    if (FAILED(hr)) return hr;
    EnterCriticalSection(&This->cs);
    This->bound = pShader;
    if (pShader) for (i = 0; i < This->nmap; i++) if (This->map[i].ps == pShader) { m = &This->map[i]; f = m->flags; break; }
    This->curmap = (m && m->entry >= 0) ? m : NULL;
    This->dirty = 1;
    if ((f ^ This->cur) & PS14_SCALE_C1_C3) { This->cur = f; ps_upload(This, 1, 3); }   /* scaling changed: c1..c3 again */
    This->cur = f;
    ps_bind_variant(This);
    LeaveCriticalSection(&This->cs);
    return hr;
}
static int is_sub(GDEV9 *This, void *t);
static int npot(UINT n) { return (n & (n - 1)) != 0; }
/* YCbCrShaderPSMask samples the mask on stage 4, which takes the dimensions of the Y plane's stage 0 (gecko_ps14.h):
 * log once when a mask/Y pair is not one the hardware samples right (cs held) */
static void ycbcr_mask_check(GDEV9 *This)
{
    static LONG once; IDirect3DBaseTexture9 *y = This->ltex[0], *m = This->ltex[3]; D3DSURFACE_DESC dy, dm;
    if (once || !y || !m || y->lpVtbl->GetType(y) != D3DRTYPE_TEXTURE || m->lpVtbl->GetType(m) != D3DRTYPE_TEXTURE) return;
    if (FAILED(((IDirect3DTexture9 *)y)->lpVtbl->GetLevelDesc((IDirect3DTexture9 *)y, 0, &dy)) ||
        FAILED(((IDirect3DTexture9 *)m)->lpVtbl->GetLevelDesc((IDirect3DTexture9 *)m, 0, &dm))) return;
    if ((dm.Width > dy.Width || dm.Height > dy.Height || (npot(dm.Width) || npot(dm.Height)) != (npot(dy.Width) || npot(dy.Height))) &&
        !InterlockedExchange(&once, 1))
        lprintf("YCbCr with mask: mask %ux%u, Y plane %ux%u - the hardware samples this pair wrongly (stage 4 / stage 0)\r\n",
                dm.Width, dm.Height, dy.Width, dy.Height);
}
/* put the program's textures and sampler states on the hardware stages the bound shader samples them on: a
 * translation's layout (gecko_ps14.h), with its unused stages empty; otherwise stage n on stage n (cs held) */
static void stages_apply(GDEV9 *This)
{
    signed char from[NSTAGE]; int p, t;
    if (This->curmap) {
        const signed char *st = GECKO_PS14[This->curmap->entry].stage;
        for (p = 0; p < NSTAGE; p++) from[p] = -1;
        for (p = 0; p < 4; p++) if (st[p] >= 0) from[(int)st[p]] = (signed char)p;
        if (st[3] == 4 && (This->curmap->flags & PS14_SCALE_C1_C3)) ycbcr_mask_check(This);
    } else for (p = 0; p < NSTAGE; p++) from[p] = (signed char)p;
    for (p = 0; p < NSTAGE; p++) {
        IDirect3DBaseTexture9 *w = from[p] >= 0 ? This->ltex[(int)from[p]] : NULL;
        if (w != This->ptex[p]) { This->real->lpVtbl->SetTexture(This->real, p, w); This->ptex[p] = w; }
        if (w) for (t = 1; t < NSAMP; t++) {
            DWORD v = This->lsamp[(int)from[p]][t];
            if (This->psamp[p][t] != v) { This->real->lpVtbl->SetSamplerState(This->real, p, (D3DSAMPLERSTATETYPE)t, v); This->psamp[p][t] = v; }
        }
    }
    This->dirty = 0;
}
static void STAGES_FOR_DRAW(GDEV9 *This)
{
    if (!This->stages_on) return;
    EnterCriticalSection(&This->cs);
    if (This->dirty) stages_apply(This);
    LeaveCriticalSection(&This->cs);
}
static HRESULT STDMETHODCALLTYPE DV_DrawPrimitive(GDEV9 *This, D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount)
{
    STAGES_FOR_DRAW(This);
    return This->real->lpVtbl->DrawPrimitive(This->real, PrimitiveType, StartVertex, PrimitiveCount);
}
static HRESULT STDMETHODCALLTYPE DV_DrawIndexedPrimitive(GDEV9 *This, D3DPRIMITIVETYPE t, INT BaseVertexIndex, UINT MinVertexIndex,
    UINT NumVertices, UINT startIndex, UINT primCount)
{
    STAGES_FOR_DRAW(This);
    return This->real->lpVtbl->DrawIndexedPrimitive(This->real, t, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount);
}
static HRESULT STDMETHODCALLTYPE DV_DrawPrimitiveUP(GDEV9 *This, D3DPRIMITIVETYPE t, UINT PrimitiveCount, CONST void *pVertexStreamZeroData,
    UINT VertexStreamZeroStride)
{
    STAGES_FOR_DRAW(This);
    return This->real->lpVtbl->DrawPrimitiveUP(This->real, t, PrimitiveCount, pVertexStreamZeroData, VertexStreamZeroStride);
}
static HRESULT STDMETHODCALLTYPE DV_DrawIndexedPrimitiveUP(GDEV9 *This, D3DPRIMITIVETYPE t, UINT MinVertexIndex, UINT NumVertices,
    UINT PrimitiveCount, CONST void *pIndexData, D3DFORMAT IndexDataFormat, CONST void *pVertexStreamZeroData, UINT VertexStreamZeroStride)
{
    STAGES_FOR_DRAW(This);
    return This->real->lpVtbl->DrawIndexedPrimitiveUP(This->real, t, MinVertexIndex, NumVertices, PrimitiveCount, pIndexData, IndexDataFormat,
                                                      pVertexStreamZeroData, VertexStreamZeroStride);
}
static HRESULT STDMETHODCALLTYPE DV_SetSamplerState(GDEV9 *This, DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD Value)
{
    if (!This->stages_on || Sampler >= NSTAGE || (DWORD)Type < 1 || (DWORD)Type >= NSAMP)
        return This->real->lpVtbl->SetSamplerState(This->real, Sampler, Type, Value);
    EnterCriticalSection(&This->cs); This->lsamp[Sampler][Type] = Value; This->dirty = 1; LeaveCriticalSection(&This->cs);
    return D3D_OK;
}
static HRESULT STDMETHODCALLTYPE DV_GetSamplerState(GDEV9 *This, DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD *pValue)
{
    if (!This->stages_on || Sampler >= NSTAGE || (DWORD)Type < 1 || (DWORD)Type >= NSAMP)
        return This->real->lpVtbl->GetSamplerState(This->real, Sampler, Type, pValue);
    if (!pValue) return D3DERR_INVALIDCALL;
    EnterCriticalSection(&This->cs); *pValue = This->lsamp[Sampler][Type]; LeaveCriticalSection(&This->cs);
    return D3D_OK;
}
static HRESULT STDMETHODCALLTYPE DV_GetTexture(GDEV9 *This, DWORD Stage, IDirect3DBaseTexture9 **ppTexture)
{
    if (!This->stages_on || Stage >= NSTAGE) return This->real->lpVtbl->GetTexture(This->real, Stage, ppTexture);
    if (!ppTexture) return D3DERR_INVALIDCALL;
    EnterCriticalSection(&This->cs);
    if ((*ppTexture = This->ltex[Stage]) != NULL) (*ppTexture)->lpVtbl->AddRef(*ppTexture);
    LeaveCriticalSection(&This->cs);
    return D3D_OK;
}
/* Reset puts every state back to its default: drop the layer's texture references first (the program may have
 * released D3DPOOL_DEFAULT textures that must be gone before Reset), and start again from the device's defaults */
static HRESULT STDMETHODCALLTYPE DV_Reset(GDEV9 *This, D3DPRESENT_PARAMETERS *pPresentationParameters)
{
    HRESULT hr; int st, ty;
    if (!This->stages_on) return This->real->lpVtbl->Reset(This->real, pPresentationParameters);
    EnterCriticalSection(&This->cs);
    for (st = 0; st < NSTAGE; st++) {
        if (This->ptex[st]) { This->real->lpVtbl->SetTexture(This->real, st, NULL); This->ptex[st] = NULL; }
        if (This->ltex[st]) { This->ltex[st]->lpVtbl->Release(This->ltex[st]); This->ltex[st] = NULL; }
    }
    This->l8stages = 0;
    hr = This->real->lpVtbl->Reset(This->real, pPresentationParameters);
    for (st = 0; st < NSTAGE; st++) for (ty = 1; ty < NSAMP; ty++) {
        DWORD v = 0; This->real->lpVtbl->GetSamplerState(This->real, st, (D3DSAMPLERSTATETYPE)ty, &v); This->lsamp[st][ty] = This->psamp[st][ty] = v;
    }
    if (SUCCEEDED(hr)) { This->curmap = NULL; This->bound = NULL; This->cur = 0; }    /* the pixel shader is unbound too */
    This->dirty = 1;
    LeaveCriticalSection(&This->cs);
    return hr;
}
static int is_sub(GDEV9 *This, void *t)
{
    int i;
    for (i = 0; i < This->nsub; i++) if (This->sub[i] == t) return 1;
    return 0;
}
static void sub_note(GDEV9 *This, void *t, int on)          /* cs held */
{
    int i;
    for (i = 0; i < This->nsub; i++) if (This->sub[i] == t) { if (!on) This->sub[i] = This->sub[--This->nsub]; return; }
    if (on) { if (This->nsub < NSUB) This->sub[This->nsub++] = t; else This->sub[NSUB - 1] = t; }
}
static HRESULT STDMETHODCALLTYPE DV_CreateTexture(GDEV9 *This, UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format,
    D3DPOOL Pool, IDirect3DTexture9 **ppTexture, HANDLE *pSharedHandle)
{
    D3DFORMAT f = (Format == D3DFMT_A8 && !This->a8_ok) ? D3DFMT_L8 : Format;
    HRESULT hr = This->real->lpVtbl->CreateTexture(This->real, Width, Height, Levels, Usage, f, Pool, ppTexture, pSharedHandle);
    {   static LONG k; if (InterlockedIncrement(&k) <= 60 || FAILED(hr))
        lprintf("CreateTexture %ux%u levels %u usage %08lx format %lu%s pool %u -> hr %08lx\r\n", Width, Height, Levels, Usage,
                (DWORD)Format, f != Format ? " (as L8)" : "", (UINT)Pool, (DWORD)hr); }
    if (SUCCEEDED(hr) && ppTexture && *ppTexture) {
        EnterCriticalSection(&This->cs); sub_note(This, *ppTexture, f != Format); LeaveCriticalSection(&This->cs);
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_SetTexture(GDEV9 *This, DWORD Stage, IDirect3DBaseTexture9 *pTexture)
{
    HRESULT hr = D3D_OK;
    if (!This->stages_on || Stage >= NSTAGE) hr = This->real->lpVtbl->SetTexture(This->real, Stage, pTexture);
    if (SUCCEEDED(hr) && Stage < NSTAGE) {
        unsigned was;
        EnterCriticalSection(&This->cs);
        if (This->stages_on) {                  /* bound on the hardware at the next draw (stages_apply) */
            IDirect3DBaseTexture9 *old = This->ltex[Stage];
            if (pTexture) pTexture->lpVtbl->AddRef(pTexture);
            This->ltex[Stage] = pTexture; This->dirty = 1;
            if (old) old->lpVtbl->Release(old);
        }
        if (Stage < 4) {
            unsigned bit = 1u << Stage;
            was = This->l8stages;
            if (pTexture && is_sub(This, pTexture)) This->l8stages |= bit; else This->l8stages &= ~bit;
            if (was != This->l8stages) ps_bind_variant(This);
        }
        LeaveCriticalSection(&This->cs);
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_SetPixelShaderConstantF(GDEV9 *This, UINT StartRegister, CONST float *pConstantData, UINT Vector4fCount)
{
    HRESULT hr; UINT i;
    if (!pConstantData) return D3DERR_INVALIDCALL;
    if ((This->real_ps & 0xFFFF) >= 0x0200)               /* real shader 2.0 hardware: nothing to adapt */
        return This->real->lpVtbl->SetPixelShaderConstantF(This->real, StartRegister, pConstantData, Vector4fCount);
    if (StartRegister + Vector4fCount > 32) return D3DERR_INVALIDCALL;   /* ps_2_0 has c0..c31 */
    EnterCriticalSection(&This->cs);
    for (i = 0; i < Vector4fCount; i++) {
        This->pc[StartRegister + i][0] = pConstantData[4 * i];     This->pc[StartRegister + i][1] = pConstantData[4 * i + 1];
        This->pc[StartRegister + i][2] = pConstantData[4 * i + 2]; This->pc[StartRegister + i][3] = pConstantData[4 * i + 3];
    }
    hr = ps_upload(This, StartRegister, Vector4fCount);
    LeaveCriticalSection(&This->cs);
    return hr;
}

/* ------------------------------------------------------------------ exports */
IDirect3D9 *WINAPI Direct3DCreate9(UINT sdk)
{
    T_C9 c = (T_C9)(void *)real_proc("Direct3DCreate9"); IDirect3D9 *r; GD3D9 *w;
    if (!c) { lprintf("Direct3DCreate9(%u): no real Direct3DCreate9\r\n", sdk); return NULL; }
    r = c(sdk);
    lprintf("Direct3DCreate9(%u) -> %08lx\r\n", sdk, (DWORD)(ULONG_PTR)r);
    if (!r) return NULL;
    if (!(w = (GD3D9 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*w)))) { r->lpVtbl->Release(r); return NULL; }
    w->lpVtbl = &D9_vtbl; w->real = r; w->ref = 1;
    return (IDirect3D9 *)w;
}
/* the rest of d3d9.dll's exports, forwarded unchanged */
#define FWD(ret, name, params, args, fail) \
    ret WINAPI name params { typedef ret (WINAPI *T) params; T f = (T)(void *)real_proc(#name); if (!f) return fail; return f args; }
FWD(void *, Direct3DShaderValidatorCreate9, (void), (), NULL)
FWD(int, D3DPERF_BeginEvent, (D3DCOLOR c, LPCWSTR n), (c, n), -1)
FWD(int, D3DPERF_EndEvent, (void), (), -1)
FWD(DWORD, D3DPERF_GetStatus, (void), (), 0)
FWD(BOOL, D3DPERF_QueryRepeatFrame, (void), (), FALSE)
void WINAPI D3DPERF_SetMarker(D3DCOLOR c, LPCWSTR n) { typedef void (WINAPI *T)(D3DCOLOR, LPCWSTR); T f = (T)(void *)real_proc("D3DPERF_SetMarker"); if (f) f(c, n); }
void WINAPI D3DPERF_SetOptions(DWORD o) { typedef void (WINAPI *T)(DWORD); T f = (T)(void *)real_proc("D3DPERF_SetOptions"); if (f) f(o); }
void WINAPI D3DPERF_SetRegion(D3DCOLOR c, LPCWSTR n) { typedef void (WINAPI *T)(D3DCOLOR, LPCWSTR); T f = (T)(void *)real_proc("D3DPERF_SetRegion"); if (f) f(c, n); }
void WINAPI DebugSetMute(void) { typedef void (WINAPI *T)(void); T f = (T)(void *)real_proc("DebugSetMute"); if (f) f(); }

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID res)
{
    (void)res;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst; DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_lcs); log_open();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log != INVALID_HANDLE_VALUE) {
            lputs("process detach\r\n");
            EnterCriticalSection(&g_lcs); CloseHandle(g_log); g_log = INVALID_HANDLE_VALUE; LeaveCriticalSection(&g_lcs);
        }
    }
    return TRUE;
}
