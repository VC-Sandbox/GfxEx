/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * gfxd3d9.c - GfxEx Direct3D 9 layer.
 *
 * A d3d9.dll stand-in, installed as d3d9.dll in a program's own folder (GFXSETUP.EXE does that): Windows looks in the
 * program's folder first and d3d9.dll is no KnownDLL, so this works the same on Windows 98 / ME, 2000, XP and Vista to
 * 11 (32-bit programs; also on 64-bit Windows), with any GPU and without KernelEx. (KernelEx-NG's optional
 * KexNG "D3D9Layer" value can load it under its own name gfxd3d9.dll too.) It loads the real <system>\D3D9.DLL by
 * full path and forwards everything. For a listed program (below) on hardware with pixel shader 1.4 but not 2.0
 * (ATI R200 family, e.g. a Mobility Radeon 9000: VS 1.1 / PS 1.4) it also:
 *   - reports vertex and pixel shader 2.0 (Mypal 78's Direct3D 9 compositor requires both) and A8 textures (made L8);
 *   - creates the device with software vertex processing when the hardware lacks vertex shader 2.0;
 *   - runs the ps_2_0 shaders of Gecko's compositor as ps_1_4 versions (gecko_ps14.h, matched by bytecode hash),
 *     with the constants adapted, and works around the driver's texture-stage bugs (README "Stage 2 result").
 * The ps_1_4 shaders are assembled at build time (gen_ps14.py): no D3DX is needed. Program shaders are logged with a
 * disassembly when d3dx9_31.dll (or older) happens to be installed.
 *
 * The layer changes behaviour only for the programs listed in HKLM\Software\GfxEx\D3D9 "Programs" (exe names,
 * separated by ';'): its translations cover one known shader set, so for any other program raised caps would make it
 * choose shaders that cannot run. Every other process gets the real d3d9.dll unchanged (pure forwarding).
 * On every other GPU (shader model 2.0 and up, or below ps_1_4) all programs get the real d3d9.dll unchanged.
 * Log: GFXEX_D3D9.LOG next to this DLL (in %TEMP% when that folder is not writable).
 * Imports: KERNEL32, USER32 (wvsprintfA), ADVAPI32 (registry) only.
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
typedef struct { IDirect3DPixelShader9 *ps; unsigned flags; int entry; IDirect3DPixelShader9 *var[NVAR], *alt[NVAR]; } PSMAP;   /* alt: the variants of PS14_ALT */
#define NSUB 256                    /* textures created as L8 for A8 */
#define NVSMAP 512                  /* vertex shaders with a remapped twin */
#define NSC 16                      /* swap chain wrappers per device (statistics only) */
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
    int np_seen;                    /* 1 = a non-power-of-two (NPOT) texture was read since the device was made or reset (scale_reset) */
    float inset[6][4]; int inset_set;   /* c[VS_INSET..] as last given to the device; inset_set: they are valid */
    IDirect3DTexture9 *rs_tex; IDirect3DPixelShader9 *rs_ps; int rs_failed;    /* scale_reset's own */
    int use_alt;                    /* 1 = the bound YCbCr + mask shader draws with its PS14_ALT layout (mask wider or higher than Y) */
    PSMAP *curmap;                  /* map entry of the bound translated shader, or NULL */
    IDirect3DPixelShader9 *bound;   /* the variant last given to the real device */
    /* texture stages 0..7 on ps_1_4 hardware (gecko_ps14.h "Texture stages"): the program's bindings and sampler
     * states, and what the hardware stages hold; the program's are put on the hardware stages at each draw */
    int stages_on;                  /* 1 = this device moves stages (hardware without shader 2.0) */
    int dirty;                      /* program state or the bound shader changed since the last draw */
    IDirect3DBaseTexture9 *ltex[NSTAGE];        /* the program's textures (one reference held each) */
    IDirect3DBaseTexture9 *ptex[NSTAGE];        /* on the hardware stages (referenced by the real device) */
    DWORD lsamp[NSTAGE][NSAMP], psamp[NSTAGE][NSAMP];
    int xlate;                      /* 1 = translate (listed program on ps_1_4 hardware without pixel shader 2.0) */
    int recording;                  /* between BeginStateBlock and EndStateBlock: Set* go to the real device as is */
    struct { IDirect3DVertexShader9 *vs, *twin; } vmap[NVSMAP]; int nvmap;   /* vertex shaders and their remapped twins */
    IDirect3DVertexShader9 *cur_vs; /* the program's bound vertex shader (one reference held) */
    IDirect3DPixelShader9 *cur_ps;  /* the program's bound pixel shader (one reference held; translating devices) */
    IDirect3DVertexShader9 *bound_vs; /* given to the real device (cur_vs or its twin) */
    unsigned evict;                 /* round-robin slot for full map tables */
    LONGLONG scene_t0;              /* statistics: start of the open BeginScene */
    struct GSC *sc[NSC]; int nsc;   /* statistics: swap chain wrappers (one per real swap chain) */
} GDEV9;
#include "gecko_ps14.h"
#include "gecko_ps14_bin.h"   /* generated by gen_ps14.py (build.sh) */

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
    if (g_log == INVALID_HANDLE_VALUE) {         /* program folder not writable (Program Files on Vista+): %TEMP% */
        DWORD n = GetTempPathA(MAX_PATH - 20, p);
        if (!n || n >= MAX_PATH - 20) return;
        lstrcatA(p, "GFXEX_D3D9.LOG");
        g_log = CreateFileA(p, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        if (g_log == INVALID_HANDLE_VALUE) return;
    }
    SetFilePointer(g_log, 0, NULL, FILE_END);
    GetLocalTime(&t); GetModuleFileNameA(NULL, exe, MAX_PATH);
    lprintf("\r\n##### GfxEx d3d9 (listed in GfxEx\\D3D9 Programs), process %08lx %04d-%02d-%02d %02d:%02d:%02d  %s\r\n",
            GetCurrentProcessId(), t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, exe);
}

/* ------------------------------------------------------------------ the real d3d9.dll */
/* is this process one of HKLM\Software\GfxEx\D3D9 "Programs" (exe base names, ';' or ',' separated)? */
static int g_active, g_stats;
static void program_check(void)
{
    char exe[MAX_PATH], list[1024], *b = exe, *p, *q; HKEY k; DWORD t = 0, cb = sizeof(list) - 1; LONG r; int stats = 0;
    if (!GetModuleFileNameA(NULL, exe, MAX_PATH)) return;
    for (p = exe; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\GfxEx\\D3D9", 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return;
    r = RegQueryValueExA(k, "Programs", NULL, &t, (LPBYTE)list, &cb);
    {   char v[8]; DWORD tv = 0, cv = sizeof(v) - 1;          /* "Stats" = "1": per-second call timings in the log */
        if (RegQueryValueExA(k, "Stats", NULL, &tv, (LPBYTE)v, &cv) == ERROR_SUCCESS && tv == REG_SZ && cv && v[0] == '1') stats = 1; }
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || t != REG_SZ) return;
    list[cb < sizeof(list) ? cb : sizeof(list) - 1] = 0;
    for (p = list; *p; p = q) {
        char c; while (*p == ';' || *p == ',' || *p == ' ') p++;
        for (q = p; *q && *q != ';' && *q != ','; q++) ;
        while (q > p && q[-1] == ' ') q--;
        c = *q; *q = 0;
        if (*p && !lstrcmpiA(p, b)) g_active = 1;
        *q = c; while (*q == ' ') q++;
        if (g_active) break;
    }
    g_stats = g_active && stats;             /* statistics only for listed programs */
}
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

/* ------------------------------------------------------------------ statistics (HKLM\Software\GfxEx\D3D9 "Stats"="1")
 * Per call type: count, total and worst time; one log line per second (written at a present). Device thread only
 * in practice (Gecko's compositor); a lock keeps the counters consistent anyway. */
enum { ST_PRESENT, ST_SCPRESENT, ST_UPDSURF, ST_UPDTEX, ST_DRAW, ST_SCENE, ST_CLEAR, ST_STRETCH, ST_GETRT, ST_APPLY, ST_CTSYS, ST_CTDEF, ST_CTOTHER, ST_TCL, ST_N };
static const char *const ST_NAME[ST_N] = { "Present", "SC.Present", "UpdateSurface", "UpdateTexture", "Draw", "Begin..EndScene",
                                           "Clear", "StretchRect", "GetRenderTargetData", "stage layout",
                                           "CreateTexture(SYSTEMMEM)", "CreateTexture(DEFAULT)", "CreateTexture(other)",
                                           "TestCooperativeLevel" };
static struct { DWORD n; LONGLONG sum, max; } g_st[ST_N];
static LONGLONG g_freq, g_st_t0, g_last_present, g_max_gap; static DWORD g_upd_kb, g_presents;
static CRITICAL_SECTION g_scs;
static LONGLONG qpc(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static void st_init(void)                   /* DllMain (process attach) when statistics are on */
{
    InitializeCriticalSection(&g_scs);
    { LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_freq = f.QuadPart ? f.QuadPart : 1; }
    g_st_t0 = qpc();
}
static void st_add(int k, LONGLONG t0)
{
    LONGLONG d = qpc() - t0;
    EnterCriticalSection(&g_scs);
    g_st[k].n++; g_st[k].sum += d; if (d > g_st[k].max) g_st[k].max = d;
    LeaveCriticalSection(&g_scs);
}
static DWORD US(LONGLONG x)                  /* microseconds; double: no 64-bit division (no libgcc import) */
{
    double u = (double)x * 1000000.0 / (double)g_freq;
    return u <= 0.0 ? 0 : u >= 4294967295.0 ? 0xFFFFFFFFu : (DWORD)u;
}
static void st_present_mark(void)      /* after each present: gap statistics, and the per-second line */
{
    LONGLONG now = qpc(); int k; char line[1024]; int n;
    EnterCriticalSection(&g_scs);
    g_presents++;
    if (g_last_present && now - g_last_present > g_max_gap) g_max_gap = now - g_last_present;
    g_last_present = now;
    if (now - g_st_t0 >= g_freq) {
        n = wsprintfA(line, "stats %lu ms: presents %lu, longest gap %lu ms, uploads %lu KB |", US(now - g_st_t0) / 1000, g_presents, US(g_max_gap) / 1000, g_upd_kb);
        for (k = 0; k < ST_N; k++) if (g_st[k].n && n < (int)sizeof(line) - 80)
            n += wsprintfA(line + n, " %s %lu: %lu us (max %lu)", ST_NAME[k], g_st[k].n, US(g_st[k].sum), US(g_st[k].max));
        lstrcpyA(line + n, "\r\n");
        for (k = 0; k < ST_N; k++) g_st[k].n = 0, g_st[k].sum = g_st[k].max = 0;
        g_presents = 0; g_max_gap = 0; g_upd_kb = 0; g_st_t0 = now;
        LeaveCriticalSection(&g_scs);
        lputs(line);
        return;
    }
    LeaveCriticalSection(&g_scs);
}
/* ------------------------------------------------------------------ caps */
/* hardware whose pixel shaders the layer can stand in for: ps_1_4 but not 2.0 (ATI R200 family: Radeon 8500-9250,
   Mobility 9000/9200). Any other GPU - shader model 2.0 and up, or below 1.4 (GeForce 3/4 Ti, no shaders) - is
   passed through unchanged, so programs keep their own fallbacks there. */
static int ps14_class(DWORD ps) { ps &= 0xFFFF; return ps >= 0x0104 && ps < 0x0200; }
static void patch_caps(D3DCAPS9 *c, const char *who)
{
    DWORD vs = c->VertexShaderVersion, ps = c->PixelShaderVersion;
    if (c->DeviceType != D3DDEVTYPE_HAL) return;
    if (!ps14_class(ps)) {             /* shader model 2.0+ or below 1.4: caps unchanged */
        static LONG once0; if (!InterlockedExchange(&once0, 1))
            lprintf("%s GetDeviceCaps: VS %04lx, PS %04lx - unchanged (%s)\r\n", who, vs & 0xFFFF, ps & 0xFFFF,
                    (ps & 0xFFFF) >= 0x0200 ? "already 2.0 or higher" : "below ps_1_4: the program uses its own fallback");
        return;
    }
    if ((c->VertexShaderVersion & 0xFFFF) < 0x0200) {
        c->VertexShaderVersion = D3DVS_VERSION(2, 0);
        if (c->MaxVertexShaderConst < 256) c->MaxVertexShaderConst = 256;
        c->VS20Caps.Caps = 0; c->VS20Caps.DynamicFlowControlDepth = 0;
        c->VS20Caps.NumTemps = 12; c->VS20Caps.StaticFlowControlDepth = 1;
        if (c->MaxVShaderInstructionsExecuted < 65535) c->MaxVShaderInstructionsExecuted = 65535;
    }
    {
        c->PixelShaderVersion = D3DPS_VERSION(2, 0);
        c->PS20Caps.Caps = 0; c->PS20Caps.DynamicFlowControlDepth = 0; c->PS20Caps.NumTemps = 12;
        c->PS20Caps.StaticFlowControlDepth = 0; c->PS20Caps.NumInstructionSlots = 96;
        if (c->MaxPShaderInstructionsExecuted < 96) c->MaxPShaderInstructionsExecuted = 96;
    }
    {   static LONG once; if (!InterlockedExchange(&once, 1))
        lprintf("%s GetDeviceCaps: VS %04lx -> %04lx, PS %04lx -> %04lx%s\r\n", who, vs & 0xFFFF,
                c->VertexShaderVersion & 0xFFFF, ps & 0xFFFF, c->PixelShaderVersion & 0xFFFF,
                " (raised to 2.0)"); }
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

/* stages whose "%An" placeholder the shader uses */
static unsigned ps14_uses(int i)
{
    const char *a = GECKO_PS14[i].asm14; unsigned u = 0;
    for (; *a; a++) if (a[0] == '%' && a[1] == 'A' && a[2] >= '0' && a[2] <= '3') u |= 1u << (a[2] - '0');
    return u;
}
/* the ps_1_4 token stream of entry i for stand-in pattern v (bit n: stage n is an L8 stand-in -> ".b");
 * assembled at build time by gen_ps14.py (gecko_ps14_bin.h), so no D3DX is needed at run time */
static const DWORD *ps14_code(int i, unsigned v)
{
    if (i < 0 || i >= (int)GECKO_PS14_COUNT || v >= NVAR || (v & ~ps14_uses(i))) return NULL;
    return (const DWORD *)GECKO_PS14_BIN[i][v];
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
/* will a device on this adapter translate (listed program, ps_1_4 hardware without pixel shader 2.0)? */
static int adapter_xlate(IDirect3D9 *d, UINT Adapter, D3DDEVTYPE DeviceType)
{
    D3DCAPS9 c;
    return g_active && DeviceType == D3DDEVTYPE_HAL && SUCCEEDED(d->lpVtbl->GetDeviceCaps(d, Adapter, DeviceType, &c)) &&
           ps14_class(c.PixelShaderVersion);
}
static HRESULT STDMETHODCALLTYPE D9_GetDeviceCaps(GD3D9 *This, UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS9 *pCaps)
{
    HRESULT hr = This->real->lpVtbl->GetDeviceCaps(This->real, Adapter, DeviceType, pCaps);
    if (SUCCEEDED(hr) && pCaps && g_active) patch_caps(pCaps, "IDirect3D9");
    return hr;
}
static HRESULT STDMETHODCALLTYPE D9_CheckDeviceFormat(GD3D9 *This, UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat,
    DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat)
{
    HRESULT hr = This->real->lpVtbl->CheckDeviceFormat(This->real, Adapter, DeviceType, AdapterFormat, Usage, RType, CheckFormat);
    if (FAILED(hr) && CheckFormat == D3DFMT_A8 && adapter_xlate(This->real, Adapter, DeviceType) && RType == D3DRTYPE_TEXTURE && !(Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) &&
        SUCCEEDED(This->real->lpVtbl->CheckDeviceFormat(This->real, Adapter, DeviceType, AdapterFormat, Usage, RType, D3DFMT_L8)))
        hr = D3D_OK;                 /* the device makes L8 stand-ins (DV_CreateTexture) */
    return hr;
}
static HRESULT STDMETHODCALLTYPE D9_CreateDevice(GD3D9 *This, UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow,
    DWORD BehaviorFlags, D3DPRESENT_PARAMETERS *pPresentationParameters, IDirect3DDevice9 **ppReturnedDeviceInterface)
{
    DWORD fl = BehaviorFlags; HRESULT hr; IDirect3DDevice9 *d = NULL; GDEV9 *w; int swvp;
    if (!ppReturnedDeviceInterface) return D3DERR_INVALIDCALL;
    *ppReturnedDeviceInterface = NULL;
    {   D3DCAPS9 hc;   /* vs_2_0 on hardware without it: the runtime runs it on the CPU (software vertex processing) */
        swvp = g_active && DeviceType == D3DDEVTYPE_HAL && SUCCEEDED(This->real->lpVtbl->GetDeviceCaps(This->real, Adapter, DeviceType, &hc)) &&
               ps14_class(hc.PixelShaderVersion) && (hc.VertexShaderVersion & 0xFFFF) < 0x0200; }
    if (swvp && (fl & (D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MIXED_VERTEXPROCESSING)))
        fl = (fl & ~(D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MIXED_VERTEXPROCESSING)) | D3DCREATE_SOFTWARE_VERTEXPROCESSING;
    if (swvp || adapter_xlate(This->real, Adapter, DeviceType)) fl &= ~D3DCREATE_PUREDEVICE;   /* the layer reads state back */
    hr = This->real->lpVtbl->CreateDevice(This->real, Adapter, DeviceType, hFocusWindow, fl, pPresentationParameters, &d);
    if (pPresentationParameters) lprintf("  present parameters: swap effect %u, interval %08lx, buffers %u, flags %08lx\r\n",
        (UINT)pPresentationParameters->SwapEffect, pPresentationParameters->PresentationInterval, pPresentationParameters->BackBufferCount, pPresentationParameters->Flags);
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
    w->xlate = g_active && ps14_class(w->real_ps);
    {   D3DDISPLAYMODE dm;
        w->a8_ok = !w->xlate || (SUCCEEDED(This->real->lpVtbl->GetAdapterDisplayMode(This->real, Adapter, &dm)) &&
                   SUCCEEDED(This->real->lpVtbl->CheckDeviceFormat(This->real, Adapter, DeviceType, dm.Format, 0, D3DRTYPE_TEXTURE, D3DFMT_A8)));
        if (!w->a8_ok) lputs("  device: no A8 textures - L8 stand-ins\r\n"); }
    if (w->xlate) {
        int st, ty; w->stages_on = 1;
        for (st = 0; st < NSTAGE; st++) for (ty = 1; ty < NSAMP; ty++) {
            DWORD v = 0; d->lpVtbl->GetSamplerState(d, st, (D3DSAMPLERSTATETYPE)ty, &v); w->lsamp[st][ty] = w->psamp[st][ty] = v;
        }
    }
    lprintf("  device: real pixel shader version %04lx%s\r\n", w->real_ps, w->xlate ? " - ps_2_0 shaders get ps_1_4 versions" : " - pass-through");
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
        for (i = 0; i < This->nmap; i++) for (k = 0; k < NVAR; k++) {
            if (k && This->map[i].var[k]) This->map[i].var[k]->lpVtbl->Release(This->map[i].var[k]);
            if (This->map[i].alt[k]) This->map[i].alt[k]->lpVtbl->Release(This->map[i].alt[k]); }
        for (i = 0; i < NSTAGE; i++) if (This->ltex[i]) This->ltex[i]->lpVtbl->Release(This->ltex[i]);
        for (i = 0; i < This->nvmap; i++) if (This->vmap[i].twin) This->vmap[i].twin->lpVtbl->Release(This->vmap[i].twin);
        if (This->rs_tex) This->rs_tex->lpVtbl->Release(This->rs_tex);
        if (This->rs_ps) This->rs_ps->lpVtbl->Release(This->rs_ps);
        if (This->cur_vs) This->cur_vs->lpVtbl->Release(This->cur_vs);
        if (This->cur_ps) This->cur_ps->lpVtbl->Release(This->cur_ps);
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
    if (SUCCEEDED(hr) && pCaps && g_active) patch_caps(pCaps, "IDirect3DDevice9");
    return hr;
}
/* vs_2_0 token stream for the ps_1_4 translations (gecko_ps14.h "Texture stages"): the driver scales non-power-of-two
 * texture coordinates per coordinate register, so every texture stage needs its own. Writes to oT0 (the program's texture
 * coordinates) and oT1 (the mask's: x, y, z) go to temporaries, and at the end
 *   oT0..oT3 = oT0 * scale + offset, oT4 and oT5 = the mask's with xy * scale + z * offset and z also in w,
 * scale and offset of stage n in c[VS_INSET + n] (x, y = scale, z, w = offset; coords_inset). Destination register type 6 =
 * D3DSPR_TEXCRDOUT. Returns a HeapAlloc'd copy, or NULL: not vs_2_0, flow control, or registers in use that it needs. */
#define VS_INSET 240
#define VS_TT 11                    /* r11 = texture coordinates, r10 = the mask's, r9 = scratch */
#define VS_TM 10
#define VS_TS 9
static DWORD *vs_remap(const DWORD *t, DWORD n)
{
    DWORD *o, i = 1, k = 1, len, c, r, mt = 0, mm = 0;
#define TEMP(n, m) (0x80000000u | ((DWORD)(m) << 16) | (n))
#define OUTT(n, m) (0xE0000000u | ((DWORD)(m) << 16) | (n))
#define CNST(n, sw) (0xA0000000u | ((DWORD)(sw) << 16) | (VS_INSET + (n)))
#define TSRC(n, sw) (0x80000000u | ((DWORD)(sw) << 16) | (n))
    if (!n || ((t[0] >> 16) != 0xFFFE) || ((t[0] >> 8) & 0xFF) != 2) return NULL;
    if (!(o = (DWORD *)HeapAlloc(GetProcessHeap(), 0, (n + 64) * sizeof(DWORD)))) return NULL;
    o[0] = t[0];
    while (i < n - 1) {
        DWORD tok = t[i], op = tok & 0xFFFF;
        if (op == 0xFFFE) { len = (tok >> 16) & 0x7FFF; for (c = 0; c <= len; c++) o[k++] = t[i + c]; i += 1 + len; continue; }
        len = (tok >> 24) & 0x0F;
        for (c = 0; c <= len; c++) o[k + c] = t[i + c];
        if ((op >= 0x19 && op <= 0x1E) || (op >= 0x26 && op <= 0x2D)) goto no;                           /* call .. label, rep .. breakc */
        if (len && op != 0x1F && op != 0x2F && op != 0x30 && op != 0x51) for (c = 1; c <= len; c++) {   /* not dcl, defb, defi, def */
            DWORD d = t[i + c], type = ((d >> 28) & 7) | ((d >> 8) & 0x18), reg = d & 0x7FF;
            if ((type == 0 && reg >= VS_TS) || (type == 2 && reg >= VS_INSET) || (c > 1 && (d & 0x2000))) goto no;    /* registers in use; relative addressing */
            if (c == 1 && type == 6 && reg <= 1) {
                DWORD m = (d >> 16) & 15;
                if (reg) mm |= m; else mt |= m;
                o[k + 1] = (d & ~0x70001FFFu) | (reg ? VS_TM : VS_TT);                                  /* oT0 -> r11, oT1 -> r10 */
            }
        }
        k += 1 + len; i += 1 + len;
    }
    if ((mt && (mt & 3) != 3) || (mm && (mm & 7) != 7)) goto no;
    if (mt) for (r = 0; r <= 3; r++) {
        o[k++] = 0x04000004; o[k++] = OUTT(r, 3); o[k++] = TSRC(VS_TT, 0xE4); o[k++] = CNST(r, 0x44); o[k++] = CNST(r, 0xEE);           /* mad oTr.xy, r11, c.xyxy, c.zwzw */
        if (mt & 12) { o[k++] = 0x02000001; o[k++] = OUTT(r, mt & 12); o[k++] = TSRC(VS_TT, 0xE4); }
    }
    if (mm) for (r = 4; r <= 5; r++) {
        o[k++] = 0x03000005; o[k++] = TEMP(VS_TS, 3); o[k++] = TSRC(VS_TM, 0xAA); o[k++] = CNST(r, 0xEE);                               /* mul r9.xy, r10.z, c.zwzw */
        o[k++] = 0x04000004; o[k++] = OUTT(r, 3); o[k++] = TSRC(VS_TM, 0xE4); o[k++] = CNST(r, 0x44); o[k++] = TSRC(VS_TS, 0xE4);       /* mad oTr.xy, r10, c.xyxy, r9 */
        o[k++] = 0x02000001; o[k++] = OUTT(r, 12); o[k++] = TSRC(VS_TM, 0xAA);                                                         /* mov oTr.zw, r10.z */
    }
    o[k++] = 0x0000FFFF;
    return o;
no:
    lprintf("  no twin: the shader uses registers or flow control it cannot have\r\n");
    HeapFree(GetProcessHeap(), 0, o);
    return NULL;
#undef TEMP
#undef OUTT
#undef CNST
#undef TSRC
}
/* remember vertex shader vs and its remapped twin (cs held); a released shader's address can come back */
static void vs_note(GDEV9 *This, IDirect3DVertexShader9 *vs, IDirect3DVertexShader9 *twin)
{
    int i;
    for (i = 0; i < This->nvmap; i++) if (This->vmap[i].vs == vs) break;
    if (i == This->nvmap) {
        if (This->nvmap < NVSMAP) This->nvmap++;
        else {
            do i = (int)(This->evict++ % NVSMAP); while (This->vmap[i].vs == This->cur_vs);
            lprintf("vertex shader table full (%d): twin of %08lx dropped\r\n", NVSMAP, (DWORD)(ULONG_PTR)This->vmap[i].vs);
        }
    }
    if (This->vmap[i].twin) This->vmap[i].twin->lpVtbl->Release(This->vmap[i].twin);  /* the real device keeps a bound one */
    This->vmap[i].vs = vs; This->vmap[i].twin = twin;
}
static IDirect3DVertexShader9 *vs_twin(GDEV9 *This, IDirect3DVertexShader9 *vs)   /* cs held */
{
    int i;
    if (vs) for (i = 0; i < This->nvmap; i++) if (This->vmap[i].vs == vs) return This->vmap[i].twin;
    return NULL;
}
/* the program's shader is created as it is; on translating devices a twin with per-stage texture coordinates
 * (vs_remap) is created too and used only while a translated pixel shader is bound (stages_apply) */
static HRESULT STDMETHODCALLTYPE DV_CreateVertexShader(GDEV9 *This, CONST DWORD *pFunction, IDirect3DVertexShader9 **ppShader)
{
    HRESULT hr = This->real->lpVtbl->CreateVertexShader(This->real, pFunction, ppShader);
    DWORD *m, n; IDirect3DVertexShader9 *twin = NULL;
    if (!This->xlate) return hr;
    log_shader("vertex shader", pFunction, hr);
    if (FAILED(hr) || !ppShader || !*ppShader) return hr;
    if ((n = shader_len(pFunction)) != 0 && (m = vs_remap(pFunction, n)) != NULL) {
        HRESULT h2 = This->real->lpVtbl->CreateVertexShader(This->real, m, &twin);
        lprintf("  twin with texture coordinates per stage (oT0 to oT0..oT3, oT1 to oT4 and oT5, each with its scale and offset): hr %08lx\r\n", (DWORD)h2);
        if (FAILED(h2)) twin = NULL; else log_shader("vertex shader (twin)", m, h2);
        HeapFree(GetProcessHeap(), 0, m);
    }
    EnterCriticalSection(&This->cs); vs_note(This, *ppShader, twin); LeaveCriticalSection(&This->cs);
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_SetVertexShader(GDEV9 *This, IDirect3DVertexShader9 *pShader)
{
    if (!This->stages_on || This->recording) return This->real->lpVtbl->SetVertexShader(This->real, pShader);
    EnterCriticalSection(&This->cs);
    if (pShader) pShader->lpVtbl->AddRef(pShader);
    if (This->cur_vs) This->cur_vs->lpVtbl->Release(This->cur_vs);   /* the real device holds what it has bound */
    This->cur_vs = pShader; This->dirty = 1;
    LeaveCriticalSection(&This->cs);
    return D3D_OK;                           /* given to the real device at the next draw (stages_apply) */
}
static HRESULT STDMETHODCALLTYPE DV_GetVertexShader(GDEV9 *This, IDirect3DVertexShader9 **ppShader)
{
    if (!This->stages_on) return This->real->lpVtbl->GetVertexShader(This->real, ppShader);
    if (!ppShader) return D3DERR_INVALIDCALL;
    EnterCriticalSection(&This->cs);
    if ((*ppShader = This->cur_vs) != NULL) (*ppShader)->lpVtbl->AddRef(*ppShader);
    LeaveCriticalSection(&This->cs);
    return D3D_OK;
}
static PSMAP *ps_note(GDEV9 *This, IDirect3DPixelShader9 *ps, unsigned flags, int entry)
{
    int i, k;
    EnterCriticalSection(&This->cs);
    for (i = 0; i < This->nmap; i++) if (This->map[i].ps == ps) break;   /* a released shader's address can come back */
    if (i == This->nmap) {
        if (This->nmap < NPSMAP) This->nmap++;
        else {                               /* full: reuse a slot that is not the bound shader */
            do i = (int)(This->evict++ % NPSMAP); while (&This->map[i] == This->curmap || This->map[i].ps == This->bound);
        }
    }
    for (k = 0; k < NVAR; k++) if (This->map[i].alt[k]) { This->map[i].alt[k]->lpVtbl->Release(This->map[i].alt[k]); This->map[i].alt[k] = NULL; }
    for (k = 1; k < NVAR; k++) if (This->map[i].var[k]) { This->map[i].var[k]->lpVtbl->Release(This->map[i].var[k]); This->map[i].var[k] = NULL; }
    This->map[i].ps = ps; This->map[i].flags = flags; This->map[i].entry = entry; This->map[i].var[0] = ps;
    LeaveCriticalSection(&This->cs);
    return &This->map[i];
}
#define PS14_ALT ((int)GECKO_PS14_COUNT - 1)        /* YCbCrShaderPSMask for a mask larger than Y (gecko_ps14.h, last entry) */
/* the variant of the bound translated shader for the current stand-in stages (cs held) */
static void ps_bind_variant(GDEV9 *This)
{
    PSMAP *m = This->curmap; unsigned v; int e; IDirect3DPixelShader9 *ps, **slot;
    if (!m || m->entry < 0) return;
    e = This->use_alt ? PS14_ALT : m->entry;
    v = This->l8stages & ps14_uses(e); slot = This->use_alt ? m->alt : m->var;
    if (!(ps = slot[v])) {
        const DWORD *c = ps14_code(e, v);
        if (c && SUCCEEDED(This->real->lpVtbl->CreatePixelShader(This->real, c, &ps))) {
            slot[v] = ps;
            lprintf("  ps_1_4 %s variant for L8 stand-ins on stages %x\r\n", GECKO_PS14[e].name, v);
        } else ps = m->var[0];
    }
    if (ps != This->bound) { This->real->lpVtbl->SetPixelShader(This->real, ps); This->bound = ps; }
}
/* upload the program's c[start..start+count) to the hardware, as the bound shader needs it (cs held) */
static HRESULT ps_upload(GDEV9 *This, UINT start, UINT count)
{
    float t[8][4]; UINT i, end;
    if (!This->xlate) return This->real->lpVtbl->SetPixelShaderConstantF(This->real, start, This->pc[start], count);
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
    DWORD n, h; int i;
    if (!This->xlate) return hr;
    n = shader_len(pFunction); h = n ? shader_hash(pFunction, n) : 0;
    log_shader("pixel shader", pFunction, hr);
    if (SUCCEEDED(hr)) { if (ppShader && *ppShader) ps_note(This, *ppShader, 0, -1); return hr; }
    if (!n || !ppShader) return hr;
    for (i = 0; i < (int)GECKO_PS14_COUNT; i++) if (h && GECKO_PS14[i].hash == h) break;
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
    if (FAILED(hr) || !This->xlate || This->recording) return hr;
    EnterCriticalSection(&This->cs);
    if (pShader) pShader->lpVtbl->AddRef(pShader);
    if (This->cur_ps) This->cur_ps->lpVtbl->Release(This->cur_ps);
    This->cur_ps = pShader;
    This->bound = pShader;
    if (pShader) for (i = 0; i < This->nmap; i++) if (This->map[i].ps == pShader) { m = &This->map[i]; f = m->flags; break; }
    This->curmap = (m && m->entry >= 0) ? m : NULL;
    This->use_alt = 0;                       /* decided at the next draw (stages_apply) */
    This->dirty = 1;
    if ((f ^ This->cur) & PS14_SCALE_C1_C3) { This->cur = f; ps_upload(This, 1, 3); }   /* scaling changed: c1..c3 again */
    This->cur = f;
    ps_bind_variant(This);
    LeaveCriticalSection(&This->cs);
    return hr;
}
static int is_sub(GDEV9 *This, void *t);
static int npot(UINT n) { return (n & (n - 1)) != 0; }
/* YCbCrShaderPSMask: a stage takes the dimensions of the next one in its parity class (0 <- 2, 2 <- 4, 4 <- 0) when that
 * texture is smaller. The normal layout (Y on 0, mask on 4) is right for a mask no larger than Y; 1 = the mask is wider
 * or higher, so PS14_ALT. Neither is right when only one of the two is POT: logged once (cs held) */
static int ycbcr_mask_alt(GDEV9 *This)
{
    static LONG once; IDirect3DBaseTexture9 *y = This->ltex[0], *m = This->ltex[3]; D3DSURFACE_DESC dy, dm; int fits;
    if (!y || !m || y->lpVtbl->GetType(y) != D3DRTYPE_TEXTURE || m->lpVtbl->GetType(m) != D3DRTYPE_TEXTURE) return 0;
    if (FAILED(((IDirect3DTexture9 *)y)->lpVtbl->GetLevelDesc((IDirect3DTexture9 *)y, 0, &dy)) ||
        FAILED(((IDirect3DTexture9 *)m)->lpVtbl->GetLevelDesc((IDirect3DTexture9 *)m, 0, &dm))) return 0;
    fits = dm.Width <= dy.Width && dm.Height <= dy.Height;
    if ((npot(dm.Width) || npot(dm.Height)) != (npot(dy.Width) || npot(dy.Height)) && !InterlockedExchange(&once, 1))
        lprintf("YCbCr with mask: mask %ux%u, Y plane %ux%u - the hardware samples this pair wrongly\r\n",
                dm.Width, dm.Height, dy.Width, dy.Height);
    return !fits;
}
static int tex_npot(IDirect3DBaseTexture9 *b)
{
    D3DSURFACE_DESC d;
    if (!b || b->lpVtbl->GetType(b) != D3DRTYPE_TEXTURE || FAILED(((IDirect3DTexture9 *)b)->lpVtbl->GetLevelDesc((IDirect3DTexture9 *)b, 0, &d))) return 0;
    return npot(d.Width) || npot(d.Height);
}
/* ATI's Windows 98 driver multiplies the coordinates of NPOT textures by their size, and sets that scale for other stages of
 * the parity class too. It takes the scale back only on a stage whose texture was NPOT in the draw just before; a
 * power-of-two texture on a stage no shader read in between keeps it and shows its edge texels as lines (tiletest: 32 of
 * 676 pairs of draws; seen as black and white stripes in 512x512 page tiles after a masked draw). Binding NULL, other
 * textures, shaders or sampler states does not help. So, just before a draw that reads a power-of-two texture, one 2x2
 * pixel triangle with colour and depth writes off that reads a small NPOT texture on all six stages: whenever the stages
 * were set anew (stages_apply) and an NPOT texture was read before. Not only where it is known to be needed: the runtime may
 * drop an off-screen draw, so the layer cannot know what the driver saw last. About 20 a frame in Mypal, no measurable time
 * (cs held) */
static void scale_reset(GDEV9 *This)
{
    static const DWORD PS[] = { 0xFFFF0104,                                                     /* ps_1_4 */
        0x42, 0x800F0000, 0xB0E40000, 0x42, 0x800F0001, 0xB0E40001, 0x42, 0x800F0002, 0xB0E40002,       /* texld rN, tN */
        0x42, 0x800F0003, 0xB0E40003, 0x42, 0x800F0004, 0xB0E40004, 0x42, 0x800F0005, 0xB0E40005,
        0x02, 0x800F0000, 0x80E40000, 0x80E40001, 0x02, 0x800F0000, 0x80E40000, 0x80E40002,             /* add r0, r0, rN */
        0x02, 0x800F0000, 0x80E40000, 0x80E40003, 0x02, 0x800F0000, 0x80E40000, 0x80E40004,
        0x02, 0x800F0000, 0x80E40000, 0x80E40005, 0x0000FFFF };
    float V[3][16] = { { 0, 0, 0, 1 }, { 2, 0, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0 }, { 0, 2, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1 } };
    static const D3DRENDERSTATETYPE RS[] = { D3DRS_COLORWRITEENABLE, D3DRS_ZWRITEENABLE, D3DRS_SCISSORTESTENABLE, D3DRS_CULLMODE, D3DRS_FILLMODE, D3DRS_STENCILENABLE };
    static const DWORD RV[] = { 0, FALSE, FALSE, D3DCULL_NONE, D3DFILL_SOLID, FALSE };
    IDirect3DDevice9 *r = This->real; IDirect3DVertexDeclaration9 *vd = NULL; IDirect3DVertexBuffer9 *vb = NULL; UINT off = 0, stride = 0;
    DWORD old[sizeof(RS) / sizeof(RS[0])]; D3DVIEWPORT9 vp; int p; HRESULT hr;
    if (This->rs_failed) return;
    if (!This->rs_ps) {
        if (FAILED(hr = r->lpVtbl->CreateTexture(r, 12, 12, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &This->rs_tex, NULL)) ||
            FAILED(hr = r->lpVtbl->CreatePixelShader(r, PS, &This->rs_ps))) {
            lprintf("coordinate scale reset: cannot create its objects, hr %08lx\r\n", (DWORD)hr); This->rs_failed = 1; return; }
        lprintf("coordinate scale reset in use\r\n");
    }
    r->lpVtbl->GetVertexDeclaration(r, &vd); r->lpVtbl->GetStreamSource(r, 0, &vb, &off, &stride); r->lpVtbl->GetViewport(r, &vp);
    for (p = 0; p < 3; p++) { V[p][0] += vp.X; V[p][1] += vp.Y; }    /* inside the program's viewport: changing it makes the driver lose the next draw's scissor */
    for (p = 0; p < (int)(sizeof(RS) / sizeof(RS[0])); p++) { r->lpVtbl->GetRenderState(r, RS[p], &old[p]); r->lpVtbl->SetRenderState(r, RS[p], RV[p]); }
    r->lpVtbl->SetVertexShader(r, NULL); r->lpVtbl->SetPixelShader(r, This->rs_ps); r->lpVtbl->SetFVF(r, D3DFVF_XYZRHW | D3DFVF_TEX6);
    for (p = 0; p < 6; p++) { r->lpVtbl->SetTexture(r, p, (IDirect3DBaseTexture9 *)This->rs_tex); This->ptex[p] = (IDirect3DBaseTexture9 *)This->rs_tex; }
    r->lpVtbl->DrawPrimitiveUP(r, D3DPT_TRIANGLELIST, 1, V, sizeof V[0]);      /* empties stream 0 */
    r->lpVtbl->SetVertexDeclaration(r, vd); if (vd) vd->lpVtbl->Release(vd);
    r->lpVtbl->SetStreamSource(r, 0, vb, off, stride); if (vb) vb->lpVtbl->Release(vb);
    for (p = 0; p < (int)(sizeof(RS) / sizeof(RS[0])); p++) r->lpVtbl->SetRenderState(r, RS[p], old[p]);
    r->lpVtbl->SetVertexShader(r, This->bound_vs); r->lpVtbl->SetPixelShader(r, This->bound);
}
/* When two textures of different sizes share a parity class, the driver clamps stage N at the edge of the texture on stage
 * (N+2) mod 6 if that one is larger: the outermost half texel of the smaller texture is then mixed with whatever lies
 * behind it in memory (a coloured line, 1 to 3 pixels, at the right and bottom edges of masked video). Move such a
 * texture's coordinates inwards by half a texel at each edge, so that nothing outside is read; all others: unchanged. For
 * the twin's c[VS_INSET + stage] (vs_remap; cs held) */
static void coords_inset(GDEV9 *This, const signed char *from)
{
    float v[6][4]; D3DSURFACE_DESC d[6]; int p, have = 0;
    for (p = 0; p < 6; p++) {
        IDirect3DBaseTexture9 *b = from[p] >= 0 ? This->ltex[(int)from[p]] : NULL;
        v[p][0] = v[p][1] = 1.0f; v[p][2] = v[p][3] = 0.0f;
        if (b && b->lpVtbl->GetType(b) == D3DRTYPE_TEXTURE && SUCCEEDED(((IDirect3DTexture9 *)b)->lpVtbl->GetLevelDesc((IDirect3DTexture9 *)b, 0, &d[p]))) have |= 1 << p;
    }
    for (p = 0; p < 6; p++) {
        int q = (p + 2) % 6;
        if (!(have >> p & 1) || !(have >> q & 1) || (d[q].Width <= d[p].Width && d[q].Height <= d[p].Height)) continue;
        v[p][0] = 1.0f - 1.0f / d[p].Width; v[p][1] = 1.0f - 1.0f / d[p].Height; v[p][2] = 0.5f / d[p].Width; v[p][3] = 0.5f / d[p].Height;
    }
    for (p = 0; p < 6; p++) if (!This->inset_set || v[p][0] != This->inset[p][0] || v[p][1] != This->inset[p][1] || v[p][2] != This->inset[p][2] || v[p][3] != This->inset[p][3]) {
        This->real->lpVtbl->SetVertexShaderConstantF(This->real, VS_INSET + p, v[p], 1); CopyMemory(This->inset[p], v[p], sizeof v[p]); }
    This->inset_set = 1;
}
/* put the program's textures and sampler states on the hardware stages the bound shader samples them on: a
 * translation's layout (gecko_ps14.h), with its unused stages empty; otherwise stage n on stage n (cs held) */
static void stages_apply(GDEV9 *This, int in_draw)
{
    signed char from[NSTAGE]; int p, t;
    This->use_alt = 0;
    if (This->curmap) {
        const signed char *st = GECKO_PS14[This->curmap->entry].stage;
        if (st[3] == 4 && ycbcr_mask_alt(This)) { This->use_alt = 1; st = GECKO_PS14[PS14_ALT].stage; }
        for (p = 0; p < NSTAGE; p++) from[p] = -1;
        for (p = 0; p < 4; p++) if (st[p] >= 0) from[(int)st[p]] = (signed char)p;
    } else for (p = 0; p < NSTAGE; p++) from[p] = (signed char)p;
    {   IDirect3DVertexShader9 *v = This->cur_vs, *tw = This->curmap ? vs_twin(This, v) : NULL;
        if (tw) v = tw;                     /* translated pixel shader: the per-stage coordinate twin */
        if (v != This->bound_vs) { This->real->lpVtbl->SetVertexShader(This->real, v); This->bound_vs = v; }
        if (tw) coords_inset(This, from); }
    ps_bind_variant(This);
    if (This->curmap) {
        int pot = 0;
        for (p = 0; p < 6; p++) if (from[p] >= 0 && This->ltex[(int)from[p]]) { if (tex_npot(This->ltex[(int)from[p]])) This->np_seen = 1; else pot = 1; }
        if (pot && This->np_seen && in_draw) scale_reset(This);
    } else This->np_seen = 1;                /* the program's own shaders: not followed */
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
/* the program's own state on the hardware stages, as it set it (before a state block captures; cs held) */
static void stages_identity(GDEV9 *This)
{
    int p, t; IDirect3DPixelShader9 *ps = This->cur_ps;
    for (p = 0; p < NSTAGE; p++) {
        if (This->ltex[p] != This->ptex[p]) { This->real->lpVtbl->SetTexture(This->real, p, This->ltex[p]); This->ptex[p] = This->ltex[p]; }
        for (t = 1; t < NSAMP; t++) if (This->psamp[p][t] != This->lsamp[p][t]) {
            This->real->lpVtbl->SetSamplerState(This->real, p, (D3DSAMPLERSTATETYPE)t, This->lsamp[p][t]); This->psamp[p][t] = This->lsamp[p][t]; }
    }
    if (This->cur_vs != This->bound_vs) { This->real->lpVtbl->SetVertexShader(This->real, This->cur_vs); This->bound_vs = This->cur_vs; }
    if (ps != This->bound) { This->real->lpVtbl->SetPixelShader(This->real, ps); This->bound = ps; }
    This->real->lpVtbl->SetPixelShaderConstantF(This->real, 0, This->pc[0], 8);   /* the program's values, unscaled */
    This->dirty = 1;                         /* the translation's layout again at the next draw */
}
/* after a state block was applied: take the stages, samplers and shaders from the real device (cs held) */
static void stages_resync(GDEV9 *This)
{
    int p, t, i; IDirect3DPixelShader9 *ps = NULL; IDirect3DVertexShader9 *vs = NULL;
    for (p = 0; p < NSTAGE; p++) {
        IDirect3DBaseTexture9 *tx = NULL;
        This->real->lpVtbl->GetTexture(This->real, p, &tx);              /* the reference becomes ltex's */
        if (This->ltex[p]) This->ltex[p]->lpVtbl->Release(This->ltex[p]);
        This->ltex[p] = This->ptex[p] = tx;
        for (t = 1; t < NSAMP; t++) { DWORD v = 0; This->real->lpVtbl->GetSamplerState(This->real, p, (D3DSAMPLERSTATETYPE)t, &v); This->lsamp[p][t] = This->psamp[p][t] = v; }
    }
    This->l8stages = 0;
    for (p = 0; p < 4; p++) if (This->ltex[p] && is_sub(This, This->ltex[p])) This->l8stages |= 1u << p;
    This->real->lpVtbl->GetPixelShader(This->real, &ps);
    This->bound = ps; This->curmap = NULL; This->cur = 0; This->use_alt = 0; This->np_seen = 1; This->inset_set = 0;
    if (This->cur_ps) { This->cur_ps->lpVtbl->Release(This->cur_ps); This->cur_ps = NULL; }
    if (ps) {
        IDirect3DPixelShader9 *prog = ps;
        for (i = 0; i < This->nmap; i++) {
            int k; PSMAP *m = &This->map[i];
            for (k = 0; k < NVAR; k++) if (m->var[k] == ps || m->alt[k] == ps) break;
            if (k < NVAR || m->ps == ps) { if (m->entry >= 0) This->curmap = m; This->cur = m->flags; prog = m->ps; break; }
        }
        prog->lpVtbl->AddRef(prog); This->cur_ps = prog;
        ps->lpVtbl->Release(ps);
    }
    This->real->lpVtbl->GetVertexShader(This->real, &vs);
    if (This->cur_vs) This->cur_vs->lpVtbl->Release(This->cur_vs);
    This->bound_vs = This->cur_vs = vs;      /* GetVertexShader's reference becomes cur_vs's */
    if (vs) for (i = 0; i < This->nvmap; i++) if (This->vmap[i].twin == vs) {
        This->cur_vs = This->vmap[i].vs; This->cur_vs->lpVtbl->AddRef(This->cur_vs); vs->lpVtbl->Release(vs); break; }
    This->real->lpVtbl->GetPixelShaderConstantF(This->real, 0, This->pc[0], 8);   /* as captured/recorded: unscaled */
    ps_upload(This, 0, 8);                   /* c0..c7 with the bound shader's scaling */
    This->dirty = 1;
}
static void STAGES_FOR_DRAW(GDEV9 *This)
{
    LONGLONG t0;
    if (!This->stages_on) return;
    t0 = g_stats ? qpc() : 0;
    EnterCriticalSection(&This->cs);
    if (This->dirty) stages_apply(This, 1);
    LeaveCriticalSection(&This->cs);
    if (g_stats) st_add(ST_APPLY, t0);
}
static HRESULT STDMETHODCALLTYPE DV_DrawPrimitive(GDEV9 *This, D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount)
{
    STAGES_FOR_DRAW(This);
    {   LONGLONG t0 = g_stats ? qpc() : 0; HRESULT hr = This->real->lpVtbl->DrawPrimitive(This->real, PrimitiveType, StartVertex, PrimitiveCount);
        if (g_stats) st_add(ST_DRAW, t0);
        return hr; }
}
static HRESULT STDMETHODCALLTYPE DV_DrawIndexedPrimitive(GDEV9 *This, D3DPRIMITIVETYPE t, INT BaseVertexIndex, UINT MinVertexIndex,
    UINT NumVertices, UINT startIndex, UINT primCount)
{
    STAGES_FOR_DRAW(This);
    {   LONGLONG t0 = g_stats ? qpc() : 0; HRESULT hr = This->real->lpVtbl->DrawIndexedPrimitive(This->real, t, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount);
        if (g_stats) st_add(ST_DRAW, t0);
        return hr; }
}
static HRESULT STDMETHODCALLTYPE DV_DrawPrimitiveUP(GDEV9 *This, D3DPRIMITIVETYPE t, UINT PrimitiveCount, CONST void *pVertexStreamZeroData,
    UINT VertexStreamZeroStride)
{
    STAGES_FOR_DRAW(This);
    {   LONGLONG t0 = g_stats ? qpc() : 0; HRESULT hr = This->real->lpVtbl->DrawPrimitiveUP(This->real, t, PrimitiveCount, pVertexStreamZeroData, VertexStreamZeroStride);
        if (g_stats) st_add(ST_DRAW, t0);
        return hr; }
}
static HRESULT STDMETHODCALLTYPE DV_DrawIndexedPrimitiveUP(GDEV9 *This, D3DPRIMITIVETYPE t, UINT MinVertexIndex, UINT NumVertices,
    UINT PrimitiveCount, CONST void *pIndexData, D3DFORMAT IndexDataFormat, CONST void *pVertexStreamZeroData, UINT VertexStreamZeroStride)
{
    STAGES_FOR_DRAW(This);
    return This->real->lpVtbl->DrawIndexedPrimitiveUP(This->real, t, MinVertexIndex, NumVertices, PrimitiveCount, pIndexData, IndexDataFormat,
                                                      pVertexStreamZeroData, VertexStreamZeroStride);
}
static HRESULT STDMETHODCALLTYPE DV_DrawRectPatch(GDEV9 *This, UINT Handle, CONST float *pNumSegs, CONST D3DRECTPATCH_INFO *pRectPatchInfo)
{
    STAGES_FOR_DRAW(This);
    return This->real->lpVtbl->DrawRectPatch(This->real, Handle, pNumSegs, pRectPatchInfo);
}
static HRESULT STDMETHODCALLTYPE DV_DrawTriPatch(GDEV9 *This, UINT Handle, CONST float *pNumSegs, CONST D3DTRIPATCH_INFO *pTriPatchInfo)
{
    STAGES_FOR_DRAW(This);
    return This->real->lpVtbl->DrawTriPatch(This->real, Handle, pNumSegs, pTriPatchInfo);
}
static HRESULT STDMETHODCALLTYPE DV_ProcessVertices(GDEV9 *This, UINT SrcStartIndex, UINT DestIndex, UINT VertexCount,
    IDirect3DVertexBuffer9 *pDestBuffer, IDirect3DVertexDeclaration9 *pVertexDecl, DWORD Flags)
{
    if (This->stages_on) {                   /* the program's own vertex shader (not the twin) */
        EnterCriticalSection(&This->cs);
        if (This->cur_vs != This->bound_vs) { This->real->lpVtbl->SetVertexShader(This->real, This->cur_vs); This->bound_vs = This->cur_vs; This->dirty = 1; }
        LeaveCriticalSection(&This->cs);
    }
    return This->real->lpVtbl->ProcessVertices(This->real, SrcStartIndex, DestIndex, VertexCount, pDestBuffer, pVertexDecl, Flags);
}
static HRESULT STDMETHODCALLTYPE DV_ValidateDevice(GDEV9 *This, DWORD *pNumPasses)
{
    if (This->stages_on) {                   /* validate what the next draw will use; that draw sets it again, with scale_reset */
        EnterCriticalSection(&This->cs);
        if (This->dirty) { stages_apply(This, 0); This->dirty = 1; }
        LeaveCriticalSection(&This->cs);
    }
    return This->real->lpVtbl->ValidateDevice(This->real, pNumPasses);
}
/* ---- state blocks: wrapped so that Capture records, and Apply restores, the program's own stage state */
typedef struct GSB { const IDirect3DStateBlock9Vtbl *lpVtbl; IDirect3DStateBlock9 *real; LONG ref; GDEV9 *dev; } GSB;
static HRESULT STDMETHODCALLTYPE SB_QueryInterface(GSB *This, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same_iid(riid, &IID_IUnknown) || same_iid(riid, &IID_IDirect3DStateBlock9)) { *ppv = This; InterlockedIncrement(&This->ref); return S_OK; }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE SB_AddRef(GSB *This) { return (ULONG)InterlockedIncrement(&This->ref); }
static ULONG STDMETHODCALLTYPE SB_Release(GSB *This)
{
    LONG r = InterlockedDecrement(&This->ref);
    if (!r) { GDEV9 *d = This->dev; This->real->lpVtbl->Release(This->real); HeapFree(GetProcessHeap(), 0, This); DV_Release(d); }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE SB_GetDevice(GSB *This, IDirect3DDevice9 **ppDevice)
{
    if (!ppDevice) return D3DERR_INVALIDCALL;
    InterlockedIncrement(&This->dev->ref); *ppDevice = (IDirect3DDevice9 *)This->dev;
    return D3D_OK;
}
static HRESULT STDMETHODCALLTYPE SB_Capture(GSB *This)
{
    HRESULT hr; GDEV9 *d = This->dev;
    EnterCriticalSection(&d->cs); stages_identity(d); hr = This->real->lpVtbl->Capture(This->real); ps_upload(d, 0, 8); LeaveCriticalSection(&d->cs);
    return hr;
}
static HRESULT STDMETHODCALLTYPE SB_Apply(GSB *This)
{
    HRESULT hr; GDEV9 *d = This->dev;
    EnterCriticalSection(&d->cs); stages_identity(d); hr = This->real->lpVtbl->Apply(This->real); stages_resync(d); LeaveCriticalSection(&d->cs);
    return hr;
}
static const IDirect3DStateBlock9Vtbl SB_vtbl = {
    (void *)SB_QueryInterface, (void *)SB_AddRef, (void *)SB_Release, (void *)SB_GetDevice, (void *)SB_Capture, (void *)SB_Apply };
static IDirect3DStateBlock9 *sb_wrap(GDEV9 *d, IDirect3DStateBlock9 *real)
{
    GSB *w;
    if (!real) return NULL;
    if (!(w = (GSB *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*w)))) return real;   /* unwrapped: as before */
    w->lpVtbl = &SB_vtbl; w->real = real; w->ref = 1; w->dev = d; InterlockedIncrement(&d->ref);
    return (IDirect3DStateBlock9 *)w;
}
static HRESULT STDMETHODCALLTYPE DV_CreateStateBlock(GDEV9 *This, D3DSTATEBLOCKTYPE Type, IDirect3DStateBlock9 **ppSB)
{
    HRESULT hr;
    if (!This->stages_on) return This->real->lpVtbl->CreateStateBlock(This->real, Type, ppSB);
    EnterCriticalSection(&This->cs); stages_identity(This); hr = This->real->lpVtbl->CreateStateBlock(This->real, Type, ppSB); ps_upload(This, 0, 8);
    LeaveCriticalSection(&This->cs);
    if (SUCCEEDED(hr) && ppSB) *ppSB = sb_wrap(This, *ppSB);
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_BeginStateBlock(GDEV9 *This)
{
    HRESULT hr = This->real->lpVtbl->BeginStateBlock(This->real);
    if (SUCCEEDED(hr) && This->stages_on) This->recording = 1;
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_EndStateBlock(GDEV9 *This, IDirect3DStateBlock9 **ppSB)
{
    HRESULT hr = This->real->lpVtbl->EndStateBlock(This->real, ppSB);
    if (!This->stages_on) return hr;
    This->recording = 0;
    if (SUCCEEDED(hr) && ppSB) *ppSB = sb_wrap(This, *ppSB);
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_GetPixelShaderConstantF(GDEV9 *This, UINT StartRegister, float *pConstantData, UINT Vector4fCount)
{
    UINT i;
    if (!This->xlate) return This->real->lpVtbl->GetPixelShaderConstantF(This->real, StartRegister, pConstantData, Vector4fCount);
    if (!pConstantData || StartRegister >= 32 || Vector4fCount > 32 - StartRegister) return D3DERR_INVALIDCALL;
    EnterCriticalSection(&This->cs);         /* the program's values (the hardware's are scaled / only c0..c7) */
    for (i = 0; i < 4 * Vector4fCount; i++) pConstantData[i] = This->pc[StartRegister + i / 4][i % 4];
    LeaveCriticalSection(&This->cs);
    return D3D_OK;
}
#define TIMED(k, call) do { LONGLONG t0_ = g_stats ? qpc() : 0; hr = (call); if (g_stats) st_add((k), t0_); } while (0)
static HRESULT STDMETHODCALLTYPE DV_Present(GDEV9 *This, const RECT *src_rect, const RECT *dst_rect, HWND dst_window_override, const RGNDATA *dirty_region)
{
    HRESULT hr; TIMED(ST_PRESENT, This->real->lpVtbl->Present(This->real, src_rect, dst_rect, dst_window_override, dirty_region));
    if (g_stats) st_present_mark();
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_BeginScene(GDEV9 *This)
{
    HRESULT hr = This->real->lpVtbl->BeginScene(This->real);
    if (g_stats && SUCCEEDED(hr)) This->scene_t0 = qpc();
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_EndScene(GDEV9 *This)
{
    HRESULT hr = This->real->lpVtbl->EndScene(This->real);
    if (g_stats && This->scene_t0) { st_add(ST_SCENE, This->scene_t0); This->scene_t0 = 0; }
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_Clear(GDEV9 *This, DWORD rect_count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
    HRESULT hr; TIMED(ST_CLEAR, This->real->lpVtbl->Clear(This->real, rect_count, rects, flags, color, z, stencil)); return hr;
}
static HRESULT STDMETHODCALLTYPE DV_StretchRect(GDEV9 *This, IDirect3DSurface9 *src_surface, const RECT *src_rect, IDirect3DSurface9 *dst_surface,
    const RECT *dst_rect, D3DTEXTUREFILTERTYPE filter)
{
    HRESULT hr; TIMED(ST_STRETCH, This->real->lpVtbl->StretchRect(This->real, src_surface, src_rect, dst_surface, dst_rect, filter)); return hr;
}
static HRESULT STDMETHODCALLTYPE DV_GetRenderTargetData(GDEV9 *This, IDirect3DSurface9 *pRenderTarget, IDirect3DSurface9 *pDestSurface)
{
    HRESULT hr; TIMED(ST_GETRT, This->real->lpVtbl->GetRenderTargetData(This->real, pRenderTarget, pDestSurface)); return hr;
}
/* bytes per texel of the formats update_managed copies, 0 = another format (such a texture stays as the program asked) */
static UINT can_update(D3DFORMAT f)
{
    switch (f) {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: return 4;
    case D3DFMT_R5G6B5: case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_A8L8: return 2;
    case D3DFMT_A8: case D3DFMT_L8: return 1;
    default: return 0;
    }
}
/* UpdateSurface onto a texture that DV_CreateTexture made a managed one: copy the rows (1 = done here) */
static int update_managed(IDirect3DSurface9 *src, const RECT *sr, IDirect3DSurface9 *dst, const POINT *dp, HRESULT *hr)
{
    D3DSURFACE_DESC d, s; RECT a, b; D3DLOCKED_RECT ls, ld; UINT bpp, y, h;
    if (!src || !dst || FAILED(dst->lpVtbl->GetDesc(dst, &d)) || d.Pool != D3DPOOL_MANAGED || FAILED(src->lpVtbl->GetDesc(src, &s))) return 0;
    if (s.Format != d.Format) { *hr = D3DERR_INVALIDCALL; return 1; }
    if (!(bpp = can_update(d.Format))) return 0;
    if (sr) a = *sr; else { a.left = a.top = 0; a.right = (LONG)s.Width; a.bottom = (LONG)s.Height; }
    b.left = dp ? dp->x : 0; b.top = dp ? dp->y : 0; b.right = b.left + a.right - a.left; b.bottom = b.top + a.bottom - a.top;
    if (a.left < 0 || a.top < 0 || a.right <= a.left || a.bottom <= a.top || a.right > (LONG)s.Width || a.bottom > (LONG)s.Height ||
        b.left < 0 || b.top < 0 || b.right > (LONG)d.Width || b.bottom > (LONG)d.Height) { *hr = D3DERR_INVALIDCALL; return 1; }
    if (FAILED(*hr = src->lpVtbl->LockRect(src, &ls, &a, D3DLOCK_READONLY))) return 1;
    if (SUCCEEDED(*hr = dst->lpVtbl->LockRect(dst, &ld, &b, 0))) {
        for (y = 0, h = (UINT)(a.bottom - a.top); y < h; y++) CopyMemory((BYTE *)ld.pBits + y * ld.Pitch, (const BYTE *)ls.pBits + y * ls.Pitch, (UINT)(a.right - a.left) * bpp);
        dst->lpVtbl->UnlockRect(dst);
    }
    src->lpVtbl->UnlockRect(src);
    return 1;
}
static HRESULT STDMETHODCALLTYPE DV_UpdateSurface(GDEV9 *This, IDirect3DSurface9 *src_surface, const RECT *src_rect, IDirect3DSurface9 *dst_surface,
    const POINT *dst_point)
{
    HRESULT hr;
    TIMED(ST_UPDSURF, This->xlate && update_managed(src_surface, src_rect, dst_surface, dst_point, &hr) ? hr :
          This->real->lpVtbl->UpdateSurface(This->real, src_surface, src_rect, dst_surface, dst_point));
    if (g_stats && SUCCEEDED(hr)) {
        D3DSURFACE_DESC d; DWORD px = 0;
        if (src_rect) px = (DWORD)(src_rect->right - src_rect->left) * (DWORD)(src_rect->bottom - src_rect->top);
        else if (src_surface && SUCCEEDED(src_surface->lpVtbl->GetDesc(src_surface, &d))) px = d.Width * d.Height;
        if (src_surface && SUCCEEDED(src_surface->lpVtbl->GetDesc(src_surface, &d)))
            px *= (d.Format == D3DFMT_L8 || d.Format == D3DFMT_A8) ? 1 : (d.Format == D3DFMT_A8L8 || d.Format == D3DFMT_R5G6B5) ? 2 : 4;
        EnterCriticalSection(&g_scs); g_upd_kb += px >> 10; LeaveCriticalSection(&g_scs);
    }
    return hr;
}
/* Gecko's D3D9 compositor calls this at the start of every composite attempt, also ones that then draw nothing */
static HRESULT STDMETHODCALLTYPE DV_TestCooperativeLevel(GDEV9 *This)
{
    HRESULT hr; TIMED(ST_TCL, This->real->lpVtbl->TestCooperativeLevel(This->real)); return hr;
}
static HRESULT STDMETHODCALLTYPE DV_UpdateTexture(GDEV9 *This, IDirect3DBaseTexture9 *src, IDirect3DBaseTexture9 *dst)
{
    HRESULT hr;
    if (This->xlate && src && dst && src->lpVtbl->GetType(src) == D3DRTYPE_TEXTURE && dst->lpVtbl->GetType(dst) == D3DRTYPE_TEXTURE) {
        IDirect3DTexture9 *s = (IDirect3DTexture9 *)src, *d = (IDirect3DTexture9 *)dst; D3DSURFACE_DESC dd; DWORD l, n = d->lpVtbl->GetLevelCount(d);
        if (SUCCEEDED(d->lpVtbl->GetLevelDesc(d, 0, &dd)) && dd.Pool == D3DPOOL_MANAGED && n == s->lpVtbl->GetLevelCount(s)) {
            LONGLONG t0 = g_stats ? qpc() : 0;
            for (l = 0, hr = D3D_OK; l < n && SUCCEEDED(hr); l++) {
                IDirect3DSurface9 *a = NULL, *b = NULL;
                if (FAILED(s->lpVtbl->GetSurfaceLevel(s, l, &a)) || FAILED(d->lpVtbl->GetSurfaceLevel(d, l, &b)) || !update_managed(a, NULL, b, NULL, &hr)) hr = D3DERR_INVALIDCALL;
                if (a) a->lpVtbl->Release(a);
                if (b) b->lpVtbl->Release(b);
            }
            if (g_stats) st_add(ST_UPDTEX, t0);
            return hr;
        }
    }
    TIMED(ST_UPDTEX, This->real->lpVtbl->UpdateTexture(This->real, src, dst)); return hr;
}
/* ---- swap chains: wrapped only while statistics are on, to time their Present */
typedef struct GSC { const IDirect3DSwapChain9Vtbl *lpVtbl; IDirect3DSwapChain9 *real; LONG ref; GDEV9 *dev; } GSC;
static HRESULT STDMETHODCALLTYPE SC_QueryInterface(GSC *This, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same_iid(riid, &IID_IUnknown) || same_iid(riid, &IID_IDirect3DSwapChain9)) { *ppv = This; InterlockedIncrement(&This->ref); return S_OK; }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE SC_AddRef(GSC *This) { return (ULONG)InterlockedIncrement(&This->ref); }
static ULONG STDMETHODCALLTYPE SC_Release(GSC *This)
{
    LONG r;
    EnterCriticalSection(&This->dev->cs);    /* the map lookup in sc_wrap must not hand out a dying wrapper */
    if ((r = InterlockedDecrement(&This->ref)) == 0) {
        GDEV9 *d = This->dev; int i;
        for (i = 0; i < d->nsc; i++) if (d->sc[i] == This) { d->sc[i] = d->sc[--d->nsc]; break; }
        LeaveCriticalSection(&d->cs);
        This->real->lpVtbl->Release(This->real); HeapFree(GetProcessHeap(), 0, This); DV_Release(d);
        return 0;
    }
    LeaveCriticalSection(&This->dev->cs);
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE SC_Present(GSC *This, const RECT *s, const RECT *d, HWND w, const RGNDATA *r, DWORD f)
{
    HRESULT hr; TIMED(ST_SCPRESENT, This->real->lpVtbl->Present(This->real, s, d, w, r, f));
    st_present_mark();
    return hr;
}
static HRESULT STDMETHODCALLTYPE SC_GetFrontBufferData(GSC *This, IDirect3DSurface9 *p) { return This->real->lpVtbl->GetFrontBufferData(This->real, p); }
static HRESULT STDMETHODCALLTYPE SC_GetBackBuffer(GSC *This, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface9 **pp) { return This->real->lpVtbl->GetBackBuffer(This->real, i, t, pp); }
static HRESULT STDMETHODCALLTYPE SC_GetRasterStatus(GSC *This, D3DRASTER_STATUS *p) { return This->real->lpVtbl->GetRasterStatus(This->real, p); }
static HRESULT STDMETHODCALLTYPE SC_GetDisplayMode(GSC *This, D3DDISPLAYMODE *p) { return This->real->lpVtbl->GetDisplayMode(This->real, p); }
static HRESULT STDMETHODCALLTYPE SC_GetDevice(GSC *This, IDirect3DDevice9 **pp)
{
    if (!pp) return D3DERR_INVALIDCALL;
    InterlockedIncrement(&This->dev->ref); *pp = (IDirect3DDevice9 *)This->dev; return D3D_OK;
}
static HRESULT STDMETHODCALLTYPE SC_GetPresentParameters(GSC *This, D3DPRESENT_PARAMETERS *p) { return This->real->lpVtbl->GetPresentParameters(This->real, p); }
static const IDirect3DSwapChain9Vtbl SC_vtbl = {
    (void *)SC_QueryInterface, (void *)SC_AddRef, (void *)SC_Release, (void *)SC_Present, (void *)SC_GetFrontBufferData,
    (void *)SC_GetBackBuffer, (void *)SC_GetRasterStatus, (void *)SC_GetDisplayMode, (void *)SC_GetDevice, (void *)SC_GetPresentParameters };
/* the one wrapper of a real swap chain (the caller's reference on real is handed over to it) */
static IDirect3DSwapChain9 *sc_wrap(GDEV9 *d, IDirect3DSwapChain9 *real)
{
    GSC *w = NULL; int i;
    if (!real) return real;
    EnterCriticalSection(&d->cs);
    for (i = 0; i < d->nsc; i++) if (d->sc[i]->real == real) { w = d->sc[i]; InterlockedIncrement(&w->ref); break; }
    if (w) { LeaveCriticalSection(&d->cs); real->lpVtbl->Release(real); return (IDirect3DSwapChain9 *)w; }
    if (d->nsc < NSC && (w = (GSC *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*w))) != NULL) {
        w->lpVtbl = &SC_vtbl; w->real = real; w->ref = 1; w->dev = d; InterlockedIncrement(&d->ref);
        d->sc[d->nsc++] = w;
    }
    LeaveCriticalSection(&d->cs);
    return w ? (IDirect3DSwapChain9 *)w : real;     /* table full: unwrapped (not timed) */
}
static HRESULT STDMETHODCALLTYPE DV_CreateAdditionalSwapChain(GDEV9 *This, D3DPRESENT_PARAMETERS *pp, IDirect3DSwapChain9 **ppSC)
{
    HRESULT hr = This->real->lpVtbl->CreateAdditionalSwapChain(This->real, pp, ppSC);
    if (g_active && pp) lprintf("CreateAdditionalSwapChain %ux%u fmt %lu buffers %u swap effect %u interval %08lx flags %08lx windowed %d -> hr %08lx\r\n",
        pp->BackBufferWidth, pp->BackBufferHeight, (DWORD)pp->BackBufferFormat, pp->BackBufferCount, (UINT)pp->SwapEffect,
        pp->PresentationInterval, pp->Flags, pp->Windowed, (DWORD)hr);
    if (g_stats && SUCCEEDED(hr) && ppSC) *ppSC = sc_wrap(This, *ppSC);
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_GetSwapChain(GDEV9 *This, UINT i, IDirect3DSwapChain9 **ppSC)
{
    HRESULT hr = This->real->lpVtbl->GetSwapChain(This->real, i, ppSC);
    if (g_stats && SUCCEEDED(hr) && ppSC) *ppSC = sc_wrap(This, *ppSC);
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_SetSamplerState(GDEV9 *This, DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD Value)
{
    if (!This->stages_on || This->recording || Sampler >= NSTAGE || (DWORD)Type < 1 || (DWORD)Type >= NSAMP)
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
    if (SUCCEEDED(hr)) {                     /* shaders unbound and constants zero too */
        int r, c;
        This->curmap = NULL; This->bound = NULL; This->cur = 0; This->use_alt = 0; This->bound_vs = NULL; This->np_seen = 0; This->inset_set = 0;
        if (This->cur_vs) { This->cur_vs->lpVtbl->Release(This->cur_vs); This->cur_vs = NULL; }
        if (This->cur_ps) { This->cur_ps->lpVtbl->Release(This->cur_ps); This->cur_ps = NULL; }
        for (r = 0; r < 32; r++) for (c = 0; c < 4; c++) This->pc[r][c] = 0.0f;
    }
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
    HRESULT hr; int managed, in_managed; D3DPOOL first;
    /* A texture the program only fills and samples becomes a managed one: kept in system memory, brought to the card by
     * the runtime when drawn. Measured on a 32 MB Radeon 9000 at 1400x1050 (Windows 98 driver): non-power-of-two textures
     * only fit in the card's own memory, about 15 MB of it, never in AGP memory; D3DPOOL_DEFAULT ones stay there, so the
     * third window-sized one failed (D3DERR_OUTOFVIDEOMEMORY with 134 MB "free"), and a managed one made at that point
     * had nothing it could displace and drew nothing. When all are managed they make room for each other. The updates the
     * runtime refuses for managed textures (UpdateSurface, UpdateTexture) are done by update_managed. */
    managed = This->xlate && Pool == D3DPOOL_DEFAULT && !(Usage & ~D3DUSAGE_WRITEONLY) && !pSharedHandle && can_update(f);
    /* One byte per texel = video planes (new ones for every frame) and masks: small, and slower to create as managed
     * textures (720p dropped more frames), so they go to the card directly and are managed only when that fails. */
    first = managed && can_update(f) > 1 ? D3DPOOL_MANAGED : Pool;
    TIMED(Pool == D3DPOOL_SYSTEMMEM ? ST_CTSYS : Pool == D3DPOOL_DEFAULT ? ST_CTDEF : ST_CTOTHER,
          This->real->lpVtbl->CreateTexture(This->real, Width, Height, Levels, Usage, f, first, ppTexture, pSharedHandle));
    in_managed = managed && first == D3DPOOL_MANAGED;
    if (FAILED(hr) && managed) {
        static LONG n;
        if (InterlockedIncrement(&n) <= 20) lprintf("CreateTexture %ux%u format %lu in pool %u: hr %08lx, trying the other pool\r\n",
                                                   Width, Height, (DWORD)Format, (UINT)first, (DWORD)hr);
        TIMED(ST_CTDEF, This->real->lpVtbl->CreateTexture(This->real, Width, Height, Levels, Usage, f,
                                                         first == D3DPOOL_MANAGED ? Pool : D3DPOOL_MANAGED, ppTexture, NULL));
        in_managed = !in_managed;
    }
    {   static LONG k; if (InterlockedIncrement(&k) <= 60 || FAILED(hr))
        lprintf("CreateTexture %ux%u levels %u usage %08lx format %lu%s pool %u%s -> hr %08lx\r\n", Width, Height, Levels, Usage,
                (DWORD)Format, f != Format ? " (as L8)" : "", (UINT)Pool, in_managed ? " (as managed)" : "", (DWORD)hr); }
    if (SUCCEEDED(hr) && ppTexture && *ppTexture) {
        EnterCriticalSection(&This->cs); sub_note(This, *ppTexture, f != Format); LeaveCriticalSection(&This->cs);
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE DV_SetTexture(GDEV9 *This, DWORD Stage, IDirect3DBaseTexture9 *pTexture)
{
    IDirect3DBaseTexture9 *old;
    if (!This->stages_on || Stage >= NSTAGE || This->recording) return This->real->lpVtbl->SetTexture(This->real, Stage, pTexture);
    EnterCriticalSection(&This->cs);            /* bound on the hardware at the next draw (stages_apply) */
    old = This->ltex[Stage];
    if (pTexture) pTexture->lpVtbl->AddRef(pTexture);
    This->ltex[Stage] = pTexture; This->dirty = 1;
    if (old) old->lpVtbl->Release(old);
    if (Stage < 4) {
        unsigned bit = 1u << Stage, was = This->l8stages;
        if (pTexture && is_sub(This, pTexture)) This->l8stages |= bit; else This->l8stages &= ~bit;
        if (was != This->l8stages) ps_bind_variant(This);
    }
    LeaveCriticalSection(&This->cs);
    return D3D_OK;
}
static HRESULT STDMETHODCALLTYPE DV_SetPixelShaderConstantF(GDEV9 *This, UINT StartRegister, CONST float *pConstantData, UINT Vector4fCount)
{
    HRESULT hr; UINT i;
    if (!pConstantData) return D3DERR_INVALIDCALL;
    if (!This->xlate || This->recording)    /* nothing to adapt (pass-through, shader 2.0 hardware, state block recording) */
        return This->real->lpVtbl->SetPixelShaderConstantF(This->real, StartRegister, pConstantData, Vector4fCount);
    if (StartRegister >= 32 || Vector4fCount > 32 - StartRegister) return D3DERR_INVALIDCALL;   /* ps_2_0 has c0..c31 */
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
/* DebugSetLevel: its arguments are not documented, so it jumps to the real one with the caller's stack untouched */
static void WINAPI dsl_none(void) { }
void *gfx_dsl_target(void) __asm__("gfx_dsl_target");
void *gfx_dsl_target(void) { FARPROC f = real_proc("DebugSetLevel"); return f ? (void *)f : (void *)dsl_none; }
__attribute__((naked)) void WINAPI DebugSetLevel(void) { __asm__ volatile ("call gfx_dsl_target\n\tjmp *%eax"); }
/* Windows Vista and later: forwarded unwrapped (no ps_1_4-only hardware has drivers there); where the real d3d9.dll
   lacks one (Windows 98 / ME / 2000 / XP) the program gets the same failure it would get from that d3d9.dll. */
HRESULT WINAPI Direct3DCreate9Ex(UINT sdk, IDirect3D9Ex **out)
{
    typedef HRESULT (WINAPI *T)(UINT, IDirect3D9Ex **); T f = (T)(void *)real_proc("Direct3DCreate9Ex");
    if (f) return f(sdk, out);
    if (out) *out = NULL;
    return D3DERR_NOTAVAILABLE;
}
FWD(void *, Direct3DCreate9On12, (UINT sdk, void *ov, UINT n), (sdk, ov, n), NULL)
HRESULT WINAPI Direct3DCreate9On12Ex(UINT sdk, void *ov, UINT n, void **out)
{
    typedef HRESULT (WINAPI *T)(UINT, void *, UINT, void **); T f = (T)(void *)real_proc("Direct3DCreate9On12Ex");
    if (f) return f(sdk, ov, n, out);
    if (out) *out = NULL;
    return D3DERR_NOTAVAILABLE;
}
FWD(int, Direct3D9EnableMaximizedWindowedModeShim, (UINT e), (e), 0)
void WINAPI PSGPError(void *pv, DWORD id, UINT x) { typedef void (WINAPI *T)(void *, DWORD, UINT); T f = (T)(void *)real_proc("PSGPError"); if (f) f(pv, id, x); }
void WINAPI PSGPSampleTexture(void *pv, UINT st, void *a, UINT n, void *b) { typedef void (WINAPI *T)(void *, UINT, void *, UINT, void *); T f = (T)(void *)real_proc("PSGPSampleTexture"); if (f) f(pv, st, a, n, b); }

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID res)
{
    (void)res;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst; DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_lcs); program_check();
        if (g_active) log_open();            /* other programs: pure forwarding, no log */
        if (g_stats) st_init();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log != INVALID_HANDLE_VALUE) {
            lputs("process detach\r\n");
            EnterCriticalSection(&g_lcs); CloseHandle(g_log); g_log = INVALID_HANDLE_VALUE; LeaveCriticalSection(&g_lcs);
        }
    }
    return TRUE;
}
