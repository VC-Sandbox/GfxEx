/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * asmdump.c - reference token streams of the ps_1_4 translations (gecko_ps14.h), assembled by D3DX's own
 * D3DXAssembleShader (d3dx9_24..31, installed by DirectX 9.0c). Writes one line per entry and stand-in variant:
 *   <entry> <variant> <hex token> <hex token> ...
 * to the file named on the command line (default ASMDUMP.TXT). gen_ps14.py compares its own output with this file,
 * so the layer can carry pre-assembled shaders and needs no D3DX at run time. GUI program (no console on Windows 98).
 */
#include <windows.h>
#include "../gecko_ps14.h"

typedef struct XB XB;
typedef struct { HRESULT (WINAPI *QI)(XB *, REFIID, void **); ULONG (WINAPI *AddRef)(XB *); ULONG (WINAPI *Release)(XB *);
                 void *(WINAPI *Ptr)(XB *); DWORD (WINAPI *Size)(XB *); } XBV;
struct XB { const XBV *v; };
typedef HRESULT (WINAPI *T_ASM)(LPCSTR, UINT, const void *, void *, DWORD, XB **, XB **);

static unsigned uses(const char *a)
{
    unsigned u = 0;
    for (; *a; a++) if (a[0] == '%' && a[1] == 'A' && a[2] >= '0' && a[2] <= '3') u |= 1u << (a[2] - '0');
    return u;
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show)
{
    static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_28.dll", "d3dx9_27.dll", "d3dx9_26.dll", "d3dx9_25.dll", "d3dx9_24.dll" };
    T_ASM a = NULL; HANDLE f; DWORD w; int i, k, fails = 0; unsigned v; char line[256], src[2048];
    const char *out = cmd && *cmd ? cmd : "ASMDUMP.TXT";
    for (i = 0; i < (int)(sizeof(n) / sizeof(n[0])) && !a; i++) {
        HMODULE m = LoadLibraryA(n[i]);
        if (m) a = (T_ASM)(void *)GetProcAddress(m, "D3DXAssembleShader");
    }
    if (!a) { MessageBoxA(NULL, "No D3DXAssembleShader (d3dx9_24..31)", "ASMDUMP", MB_OK); return 1; }
    f = CreateFileA(out, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 2;
    for (i = 0; i < (int)GECKO_PS14_COUNT; i++) {
        unsigned u = uses(GECKO_PS14[i].asm14);
        for (v = 0; v < 16; v++) {
            const char *p; char *q = src; XB *b = NULL, *e = NULL; HRESULT hr;
            if (v & ~u) continue;
            for (p = GECKO_PS14[i].asm14; *p && q < src + sizeof(src) - 4; p++) {
                if (p[0] == '%' && p[1] == 'A' && p[2] >= '0' && p[2] <= '3') { *q++ = '.'; *q++ = (v & (1u << (p[2] - '0'))) ? 'b' : 'a'; p += 2; }
                else *q++ = *p;
            }
            *q = 0;
            hr = a(src, (UINT)lstrlenA(src), NULL, NULL, 0, &b, &e);
            wsprintfA(line, "%d %u", i, v); WriteFile(f, line, lstrlenA(line), &w, NULL);
            if (FAILED(hr) || !b) { wsprintfA(line, " FAILED %08lx", (DWORD)hr); WriteFile(f, line, lstrlenA(line), &w, NULL); fails++; }
            else {
                const DWORD *t = (const DWORD *)b->v->Ptr(b); DWORD nw = b->v->Size(b) / 4;
                for (k = 0; k < (int)nw; k++) { wsprintfA(line, " %08lx", t[k]); WriteFile(f, line, lstrlenA(line), &w, NULL); }
                b->v->Release(b);
            }
            if (e) e->v->Release(e);
            WriteFile(f, "\r\n", 2, &w, NULL);
        }
    }
    CloseHandle(f);
    return fails;
}
