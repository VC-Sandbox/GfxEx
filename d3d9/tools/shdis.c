/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* shdis <file.bin> [...] - disassemble Direct3D 9 shader token streams with D3DXDisassembleShader (d3dx9_24..31,
   whichever is installed) into <file>.asm next to each input. Used with extract_shaders.py's output on Windows 98. */
#include <windows.h>
#include <stdio.h>
typedef struct XB { struct XBV *v; } XB;
typedef struct XBV { void *qi, *ar; ULONG (WINAPI *Release)(XB *); void *(WINAPI *Ptr)(XB *); DWORD (WINAPI *Size)(XB *); } XBV;
typedef HRESULT (WINAPI *T_DIS)(const DWORD *, BOOL, LPCSTR, XB **);
int main(int argc, char **argv)
{
    static const char *const n[] = { "d3dx9_31.dll", "d3dx9_30.dll", "d3dx9_29.dll", "d3dx9_28.dll", "d3dx9_27.dll", "d3dx9_26.dll", "d3dx9_25.dll", "d3dx9_24.dll" };
    T_DIS dis = NULL; int i, bad = 0;
    for (i = 0; i < 8 && !dis; i++) { HMODULE m = LoadLibraryA(n[i]); if (m) dis = (T_DIS)(void *)GetProcAddress(m, "D3DXDisassembleShader"); }
    if (!dis) { printf("no D3DXDisassembleShader\n"); return 2; }
    for (i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb"); long sz; DWORD *b; XB *x = NULL; char o[MAX_PATH]; HRESULT hr;
        if (!f) { bad++; continue; }
        fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
        b = (DWORD *)malloc(sz + 4); fread(b, 1, sz, f); fclose(f);
        hr = dis(b, FALSE, NULL, &x);
        lstrcpynA(o, argv[i], MAX_PATH - 5); lstrcatA(o, ".asm");
        if (SUCCEEDED(hr) && x) { FILE *w = fopen(o, "wb"); if (w) { fputs((const char *)x->v->Ptr(x), w); fclose(w); } x->v->Release(x); }
        else { printf("%s: hr %08lx\n", argv[i], hr); bad++; }
        free(b);
    }
    printf("%d files, %d failed\n", argc - 1, bad);
    return bad;
}
