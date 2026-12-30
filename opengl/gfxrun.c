/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* GFXRUN.EXE - starts one program with GfxEx's OpenGL layer (gfxogl.dll beside this file), on Windows 98 / ME with KernelEx-NG build 223 or later.
 *   GFXRUN.EXE                       pick the browser: a shortcut on the desktop is made
 *   GFXRUN.EXE "C:\...\chrome.exe" [arguments]   start it (what the shortcut does)
 *   GFXRUN.EXE /u                    remove the shortcuts made by it
 * Nothing is written into the program's folder, the Windows folder or the registry: the layer is named in the environment variable KEXNG_OPENGLLAYER of the program
 * that is started, which KernelEx-NG reads. A Chromium browser also gets the switches that make it draw with OpenGL; the user sees them in this file and in the README. */
#define COBJMACROS
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>
static const char T[] = "GfxEx", SW[] = "--in-process-gpu --ignore-gpu-blocklist --use-gl=angle --use-angle=gl --disable-direct-composition --disable-gpu-rasterization";
static char dir[MAX_PATH], me[MAX_PATH];
static int say(const char *s, UINT f) { return MessageBoxA(NULL, s, T, f); }
static int chromium(const char *exe) { char d[MAX_PATH], *p; lstrcpynA(d, exe, MAX_PATH - 12); p = strrchr(d, '\\'); if (!p) return 0; if (!lstrcmpiA(p + 1, "chrome.exe") || !lstrcmpiA(p + 1, "msedge.exe")) return 1; strcpy(p + 1, "chrome.dll"); return GetFileAttributesA(d) != INVALID_FILE_ATTRIBUTES; }
/* the shortcuts on the desktop that start this file: removed (del) or only counted */
static int links(int del)
{
    WIN32_FIND_DATAA f; HANDLE h; char t[MAX_PATH], b[MAX_PATH], q[MAX_PATH]; WCHAR w[MAX_PATH]; int n = 0; if (!SHGetSpecialFolderPathA(NULL, t, CSIDL_DESKTOPDIRECTORY, 0)) return 0;
    sprintf(b, "%.200s\\*.lnk", t); h = FindFirstFileA(b, &f); if (h == INVALID_HANDLE_VALUE) return 0;
    do { IShellLinkA *l; IPersistFile *p; WIN32_FIND_DATAA z; int mine = 0; sprintf(b, "%.120s\\%.130s", t, f.cFileName); if (CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&l)) continue;
        if (!IShellLinkA_QueryInterface(l, &IID_IPersistFile, (void **)&p)) { MultiByteToWideChar(CP_ACP, 0, b, -1, w, MAX_PATH); if (!IPersistFile_Load(p, w, STGM_READ) && !IShellLinkA_GetPath(l, q, MAX_PATH, &z, 0)) mine = !lstrcmpiA(q, me); if (!mine) { char s[MAX_PATH]; if (GetShortPathNameA(me, s, MAX_PATH)) mine = !lstrcmpiA(q, s); } IPersistFile_Release(p); }
        IShellLinkA_Release(l); if (mine) { n++; if (del) { DeleteFileA(b); SHChangeNotify(SHCNE_DELETE, SHCNF_PATHA, b, NULL); } } } while (FindNextFileA(h, &f));
    FindClose(h); return n;
}
static int makelink(const char *exe)
{
    IShellLinkA *l; IPersistFile *f; char t[MAX_PATH], n[MAX_PATH], a[MAX_PATH + 8], *p; WCHAR w[MAX_PATH]; HRESULT h; int k; if (!SHGetSpecialFolderPathA(NULL, t, CSIDL_DESKTOPDIRECTORY, 0) || strlen(t) > 180) return 0;
    p = strrchr(exe, '\\'); lstrcpynA(n, p ? p + 1 : exe, 60); if ((p = strrchr(n, '.'))) *p = 0; if (!lstrcmpiA(n, "chrome")) strcpy(n, "Chromium"); k = (int)strlen(t); sprintf(t + k, "\\%s (GfxEx).lnk", n);
    if (CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&l)) return 0; sprintf(a, "\"%s\"", exe);
    IShellLinkA_SetPath(l, me); IShellLinkA_SetWorkingDirectory(l, dir); IShellLinkA_SetIconLocation(l, exe, 0); IShellLinkA_SetArguments(l, a); IShellLinkA_SetDescription(l, "Drawn by the graphics card (GfxEx)");
    if (IShellLinkA_QueryInterface(l, &IID_IPersistFile, (void **)&f)) { IShellLinkA_Release(l); return 0; } MultiByteToWideChar(CP_ACP, 0, t, -1, w, MAX_PATH); h = IPersistFile_Save(f, w, TRUE); IPersistFile_Release(f); IShellLinkA_Release(l); SHChangeNotify(SHCNE_CREATE, SHCNF_PATHA, t, NULL); return h == S_OK;
}
int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR a, int sh)
{
    char dll[MAX_PATH], exe[MAX_PATH], ed[MAX_PATH], *p; static char c[8192]; int i; STARTUPINFOA s = { sizeof s }; PROCESS_INFORMATION q; (void)hi; (void)hp; (void)sh;
    GetModuleFileNameA(NULL, me, MAX_PATH); lstrcpynA(dir, me, MAX_PATH); if ((p = strrchr(dir, '\\'))) *p = 0; CoInitialize(NULL); while (*a == ' ') a++;
    if (!lstrcmpiA(a, "/u")) { i = links(1); sprintf(c, i ? "%d shortcut(s) removed from the desktop. You can delete this folder now." : "No shortcut of GfxEx was found on the desktop.", i); say(c, MB_ICONINFORMATION); return 0; }
    if (strlen(dir) > MAX_PATH - 16) return say("The folder name is too long.", MB_ICONWARNING), 1; sprintf(dll, "%s\\gfxogl.dll", dir);
    if (GetFileAttributesA(dll) == INVALID_FILE_ATTRIBUTES) return say("gfxogl.dll is missing. It has to be in the same folder as GFXRUN.EXE.", MB_ICONWARNING), 1;
    if (!*a) {
        OPENFILENAMEA o; ZeroMemory(&o, sizeof o); exe[0] = 0; o.lStructSize = 76; o.lpstrFilter = "Chromium browser (chrome.exe)\0chrome.exe\0Programs\0*.exe\0"; o.lpstrFile = exe; o.nMaxFile = MAX_PATH; o.lpstrTitle = "Which browser shall be drawn by the graphics card?"; o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameA(&o)) return 0;
        if (!chromium(exe) && say("This does not look like a Chromium browser. GfxEx's OpenGL layer is tested with Chromium only.\n\nMake the shortcut anyway?", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return 0;
        if (!makelink(exe)) return say("The shortcut could not be made.", MB_ICONWARNING), 1;
        say("There is a new shortcut on the desktop, with \"(GfxEx)\" in its name. Close the browser completely before you use it.\n\nIt stops working when this folder is moved.", MB_ICONINFORMATION); return 0; }
    if (*a == '"') { a++; p = strchr(a, '"'); if (!p || p - a >= MAX_PATH) return 1; memcpy(exe, a, p - a); exe[p - a] = 0; a = p + 1; } else { p = strchr(a, ' '); if (!p) p = a + strlen(a); if (p - a >= MAX_PATH) return 1; memcpy(exe, a, p - a); exe[p - a] = 0; a = p; }
    while (*a == ' ') a++; if (GetFileAttributesA(exe) == INVALID_FILE_ATTRIBUTES) { sprintf(c, "The program was not found:\n%s", exe); say(c, MB_ICONWARNING); return 1; }
    lstrcpynA(ed, exe, MAX_PATH); if ((p = strrchr(ed, '\\'))) *p = 0; else ed[0] = 0; SetEnvironmentVariableA("KEXNG_OPENGLLAYER", dll); if (strlen(a) > 7000) return 1; sprintf(c, "\"%s\" %s%s%s", exe, chromium(exe) ? SW : "", *a ? " " : "", a);
    if (!CreateProcessA(NULL, c, NULL, NULL, FALSE, 0, NULL, ed[0] ? ed : NULL, &s, &q)) { i = (int)GetLastError(); sprintf(c, "The program could not be started (error %d):\n%s", i, exe); say(c, MB_ICONWARNING); return 1; }
    CloseHandle(q.hThread); CloseHandle(q.hProcess); return 0;
}
