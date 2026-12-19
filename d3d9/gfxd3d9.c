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
typedef struct GDEV9 { const IDirect3DDevice9Vtbl *lpVtbl; IDirect3DDevice9 *real; LONG ref; GD3D9 *d3d; } GDEV9;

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
        This->real->lpVtbl->Release(This->real); HeapFree(GetProcessHeap(), 0, This);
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
static HRESULT STDMETHODCALLTYPE DV_CreateVertexShader(GDEV9 *This, CONST DWORD *pFunction, IDirect3DVertexShader9 **ppShader)
{
    HRESULT hr = This->real->lpVtbl->CreateVertexShader(This->real, pFunction, ppShader);
    log_shader("vertex shader", pFunction, hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_CreatePixelShader(GDEV9 *This, CONST DWORD *pFunction, IDirect3DPixelShader9 **ppShader)
{
    HRESULT hr = This->real->lpVtbl->CreatePixelShader(This->real, pFunction, ppShader);
    log_shader("pixel shader", pFunction, hr);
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
