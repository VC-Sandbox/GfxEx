/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/*
 * gfxsetup.c - GFXSETUP.EXE: installs or removes the GfxEx Direct3D 9 layer for one program.
 *
 *   GFXSETUP.EXE [program.exe]       install: copies gfxd3d9.dll (from the folder GFXSETUP.EXE runs from) into the
 *                                    program's folder as d3d9.dll and adds the program's exe name to
 *                                    HKLM\Software\GfxEx\D3D9 "Programs". Without a program, a file dialog asks.
 *   GFXSETUP.EXE /u [program.exe]    remove: deletes that d3d9.dll (only when it is this layer) and the exe name.
 *   /q                               no questions or messages (needs the program; exit code 0 = done).
 *
 * Windows loads a d3d9.dll from the program's own folder before the system one, so this works the same on
 * Windows 98 / ME, 2000, XP and Vista to 11, with any GPU, without KernelEx. The system's d3d9.dll is never touched;
 * the layer loads it by full path. An older install (GfxEx folder under Program Files + KernelEx-NG's KexNG
 * "D3D9Layer" naming it) is removed on install and on /u. GUI program (a console program would need a DOS session on
 * Windows 98); asks for administrator rights on Vista and later (manifest). Imports KERNEL32, USER32, ADVAPI32,
 * COMDLG32 only.
 */
#include <windows.h>
#include <commdlg.h>
#include <string.h>

#define KEXKEY  "Software\\KernelEx\\KexNG"
#define GFXKEY  "Software\\GfxEx\\D3D9"
#define INSTKEY "Software\\GfxEx\\D3D9\\Installed"   /* one value per install: name = the program's full path */
#define TITLE   "GfxEx Direct3D 9 layer"
#define LAYER   "gfxd3d9.dll"                 /* the layer's export-directory name: how a d3d9.dll is known as ours */

static int g_quiet;

static int say(const char *text, UINT type)
{
    if (g_quiet) return (type & MB_YESNO) ? IDYES : IDOK;
    return MessageBoxA(NULL, text, TITLE, type | MB_SETFOREGROUND);
}

static int get_sz(const char *path, const char *name, char *out, DWORD cb)
{
    HKEY k; DWORD t = 0; LONG r;
    out[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return 0;
    r = RegQueryValueExA(k, name, NULL, &t, (LPBYTE)out, &cb);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || t != REG_SZ) { out[0] = 0; return 0; }
    out[cb ? cb - 1 : 0] = 0;
    return 1;
}

static int value_exists(const char *path, const char *name)
{
    HKEY k; LONG r;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return 0;
    r = RegQueryValueExA(k, name, NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    return r == ERROR_SUCCESS || r == ERROR_MORE_DATA;
}

static int set_sz(const char *path, const char *name, const char *val)
{
    HKEY k; LONG r;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return 0;
    r = RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)val, (DWORD)lstrlenA(val) + 1);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static int key_empty(const char *path)               /* exists, with no values and no subkeys */
{
    HKEY k; DWORD nv = 1, nk = 1; LONG r;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    r = RegQueryInfoKeyA(k, NULL, NULL, NULL, &nk, NULL, NULL, &nv, NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    return r == ERROR_SUCCESS && !nv && !nk;
}

static void delete_empty_keys(void)                 /* Installed, Software\GfxEx\D3D9, Software\GfxEx when empty */
{
    if (key_empty(INSTKEY)) RegDeleteKeyA(HKEY_LOCAL_MACHINE, INSTKEY);
    if (key_empty(GFXKEY)) RegDeleteKeyA(HKEY_LOCAL_MACHINE, GFXKEY);
    if (key_empty("Software\\GfxEx")) RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\GfxEx");
}

/* is name (case-insensitive) one of the ';' / ',' separated entries of list? (the layer's own separators)
   from/to: the entry with its separator, for removal */
static int entry(const char *list, const char *name, const char **from, const char **to)
{
    const char *p = list; int n = lstrlenA(name);
    while (*p) {
        const char *e = p, *s, *t; while (*e && *e != ';' && *e != ',') e++;
        for (s = p; s < e && *s == ' '; s++) ;
        for (t = e; t > s && t[-1] == ' '; t--) ;
        if (t - s == n && CompareStringA(0x409, NORM_IGNORECASE, s, n, name, n) == CSTR_EQUAL) {
            if (from) { *from = p; *to = *e ? e + 1 : e; }
            return 1;
        }
        p = *e ? e + 1 : e;
    }
    return 0;
}

/* same file or folder, also when one path is 8.3 and the other long */
static int same_path(const char *a, const char *b)
{
    char s1[MAX_PATH], s2[MAX_PATH];
    if (!lstrcmpiA(a, b)) return 1;
    return GetShortPathNameA(a, s1, MAX_PATH) && GetShortPathNameA(b, s2, MAX_PATH) && !lstrcmpiA(s1, s2);
}

/* the folder part of a path (no trailing backslash) and the file name part; 0 if there is no folder */
static int split(const char *path, char *dir, const char **file)
{
    const char *p, *s = NULL;
    for (p = path; *p; p++) if (*p == '\\' || *p == '/') s = p;
    if (!s || s - path >= MAX_PATH - 16) return 0;
    lstrcpynA(dir, path, (int)(s - path) + 1);
    if (file) *file = s + 1;
    return 1;
}

/* the long form of a full path (a dropped file or a shortcut on Windows 98 gives 8.3 names); the layer compares the
   exe name the program runs under, which is the long one */
static void long_path(char *path)
{
    typedef DWORD (WINAPI *T)(LPCSTR, LPSTR, DWORD);
    T f = (T)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetLongPathNameA");   /* not on 95 / NT4 */
    char out[MAX_PATH]; DWORD n;
    if (f && (n = f(path, out, MAX_PATH)) && n < MAX_PATH) { lstrcpyA(path, out); return; }
    {   WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(path, &fd); char dir[MAX_PATH]; const char *file;
        if (h == INVALID_HANDLE_VALUE) return;
        FindClose(h);
        if (split(path, dir, &file) && lstrlenA(dir) + 1 + lstrlenA(fd.cFileName) < MAX_PATH)
            wsprintfA(path, "%s\\%s", dir, fd.cFileName); }
}

/* 1 = a 32-bit x86 program (the layer is 32-bit), 0 = another kind (64-bit, ARM, .NET AnyCPU), -1 = cannot be read */
static int is_x86_exe(const char *path)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    BYTE hdr[1024]; DWORD got = 0, pe; IMAGE_NT_HEADERS32 *nt; int r = 0;
    if (f == INVALID_HANDLE_VALUE) return -1;
    if (ReadFile(f, hdr, sizeof(hdr), &got, NULL) && got >= 0x40 && hdr[0] == 'M' && hdr[1] == 'Z' &&
        (pe = *(DWORD *)(hdr + 0x3C)) <= got - sizeof(IMAGE_NT_HEADERS32)) {
        nt = (IMAGE_NT_HEADERS32 *)(hdr + pe);
        if (nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.Machine == IMAGE_FILE_MACHINE_I386 &&
            nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
            r = 1;
            if (nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR &&
                nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR].VirtualAddress)
                r = 0;          /* .NET: AnyCPU runs 64-bit on 64-bit Windows; not a program the layer is for */
        }
    }
    CloseHandle(f);
    return r;
}

/* 1 = a 32-bit PE DLL whose export directory names the layer (gfxd3d9.dll), 0 = some other file, -1 = cannot be read */
static int is_layer(const char *path)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    BYTE hdr[1024]; DWORD got = 0, size, pe, nsec, i, exp_rva, name_rva = 0, nameoff = 0; int r = 0;
    IMAGE_NT_HEADERS32 *nt; IMAGE_SECTION_HEADER *sec;
    if (f == INVALID_HANDLE_VALUE) return -1;
    size = GetFileSize(f, NULL);
    if (!ReadFile(f, hdr, sizeof(hdr), &got, NULL) || got < 0x40) goto done;
    pe = *(DWORD *)(hdr + 0x3C);
    if (hdr[0] != 'M' || hdr[1] != 'Z' || got < sizeof(IMAGE_NT_HEADERS32) || pe > got - sizeof(IMAGE_NT_HEADERS32)) goto done;
    nt = (IMAGE_NT_HEADERS32 *)(hdr + pe);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT) goto done;
    exp_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    nsec = nt->FileHeader.NumberOfSections;
    sec = (IMAGE_SECTION_HEADER *)((BYTE *)&nt->OptionalHeader + nt->FileHeader.SizeOfOptionalHeader);
    if ((BYTE *)sec < hdr || (BYTE *)(sec + nsec) > hdr + got || !exp_rva) goto done;
    for (i = 0; i < nsec && !name_rva; i++)              /* the export directory's Name field (offset 12) */
        if (exp_rva >= sec[i].VirtualAddress && exp_rva - sec[i].VirtualAddress + 16 <= sec[i].SizeOfRawData) {
            DWORD off = sec[i].PointerToRawData + exp_rva - sec[i].VirtualAddress + 12;
            if (off + 4 > size || SetFilePointer(f, off, NULL, FILE_BEGIN) == 0xFFFFFFFF ||
                !ReadFile(f, &name_rva, 4, &got, NULL) || got != 4) goto done;
        }
    for (i = 0; i < nsec && name_rva && !nameoff; i++)
        if (name_rva >= sec[i].VirtualAddress && name_rva - sec[i].VirtualAddress + sizeof(LAYER) <= sec[i].SizeOfRawData)
            nameoff = sec[i].PointerToRawData + name_rva - sec[i].VirtualAddress;
    if (nameoff) {
        char n[sizeof(LAYER)];
        if (nameoff + sizeof(n) <= size && SetFilePointer(f, nameoff, NULL, FILE_BEGIN) != 0xFFFFFFFF &&
            ReadFile(f, n, sizeof(n), &got, NULL) && got == sizeof(n) && !n[sizeof(n) - 1] && !lstrcmpiA(n, LAYER))
            r = 1;
    }
done:
    CloseHandle(f);
    return r;
}

/* the older install: a gfxd3d9.dll of ours named by KernelEx-NG's KexNG "D3D9Layer". Removed; 1 if something was. */
/* the setup's own gfxd3d9.dll (next to GFXSETUP.EXE) */
static int own_layer(char *src)
{
    char *s = NULL, *p;
    if (!GetModuleFileNameA(NULL, src, MAX_PATH - 16)) return 0;
    for (p = src; *p; p++) if (*p == '\\') s = p;
    if (!s) return 0;
    lstrcpyA(s + 1, LAYER);
    return 1;
}

/* the older install: a gfxd3d9.dll of ours named by KernelEx-NG's KexNG "D3D9Layer". The value is removed; the file,
   its log and an empty GfxEx folder too - unless that file is the one this setup runs with. 1 if something was. */
static int remove_old_install(void)
{
    char cur[MAX_PATH], dir[MAX_PATH], log[MAX_PATH], src[MAX_PATH]; const char *file; HKEY k; int did = 0, il;
    if (!get_sz(KEXKEY, "D3D9Layer", cur, sizeof(cur)) || !cur[0]) return 0;
    il = is_layer(cur);
    /* another program's layer is left alone (gfxd3d9.dll is already an 8.3 name, so short paths match too) */
    if (il == 0 || !split(cur, dir, &file) || lstrcmpiA(file, LAYER)) return 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, KEXKEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        if (RegDeleteValueA(k, "D3D9Layer") == ERROR_SUCCESS) did = 1;
        RegCloseKey(k);
    }
    if (il == 1 && !(own_layer(src) && same_path(src, cur))) {
        SetFileAttributesA(cur, FILE_ATTRIBUTE_NORMAL);
        if (DeleteFileA(cur)) did = 1;
        wsprintfA(log, "%s\\GFXEX_D3D9.LOG", dir); DeleteFileA(log);
        {   const char *p, *s = NULL; for (p = dir; *p; p++) if (*p == '\\') s = p;   /* only a folder named GfxEx */
            if (s && !lstrcmpiA(s + 1, "GfxEx")) RemoveDirectoryA(dir); }   /* only when empty */
    }
    return did;
}

static int ask_program(char *out, int remove)
{
    OPENFILENAMEA o;
    out[0] = 0;
    ZeroMemory(&o, sizeof(o));
    o.lStructSize = 76;                                 /* OPENFILENAME_SIZE_VERSION_400: Windows 98 / NT4 and up */
    o.lpstrFilter = "Programs (*.exe)\0*.exe\0";
    o.lpstrFile = out; o.nMaxFile = MAX_PATH;
    o.lpstrTitle = remove ? "GfxEx: remove the Direct3D 9 layer from which program?"
                          : "GfxEx: install the Direct3D 9 layer for which program? (e.g. mypal.exe)";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    return GetOpenFileNameA(&o);
}

static int system_d3d9(char *sys, char *real)
{
    UINT n = GetSystemDirectoryA(sys, MAX_PATH - 12);
    if (!n || n >= MAX_PATH - 12) return 0;
    wsprintfA(real, "%s\\D3D9.DLL", sys);
    return 1;
}


/* other recorded installs (Installed values other than prog): same_dir = one in the same folder whose exe still exists;
   same_name = one with the same exe name whose folder still has the layer */
static void other_installs(const char *prog, int *same_dir, int *same_name)
{
    char dir[MAX_PATH], od[MAX_PATH], v[MAX_PATH], dl[MAX_PATH]; const char *exe, *oe; HKEY k; DWORD i, n;
    *same_dir = *same_name = 0;
    if (!split(prog, dir, &exe) || RegOpenKeyExA(HKEY_LOCAL_MACHINE, INSTKEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    for (i = 0; n = sizeof(v), RegEnumValueA(k, i, v, &n, NULL, NULL, NULL, NULL) == ERROR_SUCCESS; i++) {
        if (!lstrcmpiA(v, prog) || !split(v, od, &oe)) continue;
        if (same_path(od, dir) && GetFileAttributesA(v) != INVALID_FILE_ATTRIBUTES) *same_dir = 1;
        wsprintfA(dl, "%s\\d3d9.dll", od);
        if (!lstrcmpiA(oe, exe) && is_layer(dl) == 1) *same_name = 1;
    }
    RegCloseKey(k);
}

static int install(const char *prog_path)
{
    char src[MAX_PATH], dir[MAX_PATH], dst[MAX_PATH], sys[MAX_PATH], real[MAX_PATH], prog[1024], msg[2000];
    const char *exe; int old, n, x86;
    if (!own_layer(src)) { say("Could not find GFXSETUP.EXE's own folder.", MB_OK | MB_ICONSTOP); return 5; }
    if (is_layer(src) != 1) {
        wsprintfA(msg, "gfxd3d9.dll was not found next to GFXSETUP.EXE (or is not the GfxEx layer):\n%s", src);
        say(msg, MB_OK | MB_ICONSTOP); return 6;
    }
    if (!system_d3d9(sys, real) || GetFileAttributesA(real) == INVALID_FILE_ATTRIBUTES) {
        say("Direct3D 9 is not installed on this computer (no d3d9.dll in the system folder).\n"
            "Install DirectX 9.0c first. Nothing was changed.", MB_OK | MB_ICONSTOP);
        return 12;
    }
    n = lstrlenA(prog_path);
    if (!split(prog_path, dir, &exe) || !*exe || n < 5 || lstrcmpiA(prog_path + n - 4, ".exe") ||
        (GetFileAttributesA(prog_path) & FILE_ATTRIBUTE_DIRECTORY)) {    /* INVALID_FILE_ATTRIBUTES has that bit too */
        wsprintfA(msg, "Not an existing program (.exe):\n%s\n\nNothing was changed.", prog_path); say(msg, MB_OK | MB_ICONSTOP); return 3;
    }
    if ((x86 = is_x86_exe(prog_path)) != 1) {
        wsprintfA(msg, "%s\n%s\n\nThe layer is for 32-bit (x86) programs only. Nothing was changed.", prog_path,
                  x86 < 0 ? "could not be read." : "is not a 32-bit x86 program (64-bit, ARM or .NET).");
        say(msg, MB_OK | MB_ICONSTOP); return 14;
    }
    if (same_path(dir, sys)) {
        say("That program is in the Windows system folder; the layer is never put there. Nothing was changed.", MB_OK | MB_ICONSTOP);
        return 13;
    }
    wsprintfA(dst, "%s\\d3d9.dll", dir);
    if (GetFileAttributesA(dst) != INVALID_FILE_ATTRIBUTES && is_layer(dst) != 1) {
        wsprintfA(msg, "%s\nalready exists and is not the GfxEx layer (the program brings its own d3d9.dll).\n"
                       "Nothing was changed.", dst);
        say(msg, MB_OK | MB_ICONSTOP); return 11;
    }

    lstrcpyA(prog, "");
    if (!get_sz(GFXKEY, "Programs", prog, sizeof(prog)) && value_exists(GFXKEY, "Programs")) {
        say("HKLM\\Software\\GfxEx\\D3D9 \"Programs\" is not a text value of under 1024 characters.\n"
            "Nothing was changed; fix or delete that value and run this setup again.", MB_OK | MB_ICONSTOP);
        return 10;
    }
    if (!entry(prog, exe, NULL, NULL)) {
        if (lstrlenA(prog) + lstrlenA(exe) + 2 >= (int)sizeof(prog)) {
            say("HKLM\\Software\\GfxEx\\D3D9 \"Programs\" is full. Nothing was changed.", MB_OK | MB_ICONSTOP); return 10;
        }
        if (prog[0] && prog[lstrlenA(prog) - 1] != ';') lstrcatA(prog, ";");
        lstrcatA(prog, exe);
    }

    wsprintfA(msg, "Install the GfxEx Direct3D 9 layer for %s?\n\n"
                   "  Copy gfxd3d9.dll to %s\n"
                   "  Programs that get the layer's translations: %s\n\n"
                   "The system's own d3d9.dll is not changed. Close %s first.", exe, dst, prog, exe);
    if (say(msg, MB_YESNO | MB_ICONQUESTION) != IDYES) return 1;

    SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);                     /* an earlier copy from a CD is read-only */
    if (!CopyFileA(src, dst, FALSE)) {
        DWORD e = GetLastError();
        wsprintfA(msg, "Could not copy gfxd3d9.dll to\n%s\n(error %lu). Is %s running? Close it and try again.\n"
                       "On Windows Vista and later, setup needs administrator rights.", dst, e, exe);
        say(msg, MB_OK | MB_ICONSTOP); return 8;
    }
    SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
    if (!set_sz(GFXKEY, "Programs", prog) || !set_sz(INSTKEY, prog_path, "")) {
        DeleteFileA(dst);
        say("Could not write HKLM\\Software\\GfxEx\\D3D9 (administrator rights needed?). Nothing was installed.", MB_OK | MB_ICONSTOP);
        return 9;
    }
    old = remove_old_install();
    wsprintfA(msg, "Installed for %s.\n\nThe layer is used the next time %s starts.%s\n"
                   "Remove it with GFXSETUP.EXE /u.", exe, exe,
              old ? "\nThe older install (KernelEx-NG \"D3D9Layer\" + Program Files\\GfxEx) was removed." : "");
    say(msg, MB_OK | MB_ICONINFORMATION);
    return 0;
}

static int uninstall(const char *prog_path)
{
    char dir[MAX_PATH], dst[MAX_PATH], prog[1024], msg[1200], log[MAX_PATH]; const char *exe, *a, *b;
    int il, same_dir, same_name; HKEY k;
    if (!split(prog_path, dir, &exe) || !*exe) { wsprintfA(msg, "Not a program path:\n%s", prog_path); say(msg, MB_OK | MB_ICONSTOP); return 3; }
    wsprintfA(dst, "%s\\d3d9.dll", dir);
    il = is_layer(dst);
    other_installs(prog_path, &same_dir, &same_name);
    wsprintfA(msg, "Remove the GfxEx Direct3D 9 layer from %s?%s", exe,
              il == 0 ? "\n\n(The d3d9.dll in its folder is not the GfxEx layer and stays.)" :
              il < 0 ? "\n\n(Its folder has no GfxEx layer.)" :
              same_dir ? "\n\n(Another installed program uses the same folder: its d3d9.dll stays.)" : "");
    if (say(msg, MB_YESNO | MB_ICONQUESTION) != IDYES) return 1;
    if (il == 1 && !same_dir) {
        SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
        if (!DeleteFileA(dst)) {
            DWORD e = GetLastError();
            wsprintfA(msg, "%s is in use (error %lu); nothing was removed.\nClose %s and run GFXSETUP.EXE /u again.", dst, e, exe);
            say(msg, MB_OK | MB_ICONSTOP); return 8;
        }
        wsprintfA(log, "%s\\GFXEX_D3D9.LOG", dir); DeleteFileA(log);
    }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, INSTKEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegDeleteValueA(k, prog_path); RegCloseKey(k); }
    /* the exe name stays listed while another install of the same name still has the layer, and when this folder's
       d3d9.dll is not the layer (nothing of this install to undo here) */
    if (il == 1 && !same_name && get_sz(GFXKEY, "Programs", prog, sizeof(prog))) {
        while (entry(prog, exe, &a, &b)) lstrcpyA((char *)a, b);      /* drop every copy of this exe name */
        {   int n = lstrlenA(prog); while (n && (prog[n - 1] == ';' || prog[n - 1] == ',' || prog[n - 1] == ' ')) prog[--n] = 0; }
        if (prog[0]) set_sz(GFXKEY, "Programs", prog);
        else if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, GFXKEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
            RegDeleteValueA(k, "Programs"); RegDeleteValueA(k, "Stats"); RegCloseKey(k); }
    }
    remove_old_install();
    delete_empty_keys();
    wsprintfA(msg, "Removed from %s.", exe);
    say(msg, MB_OK | MB_ICONINFORMATION);
    return 0;
}

/* " /u", " -q", ... : a switch token (exactly two characters, then a blank or the end) */
static int is_switch(const char *p)
{
    return (*p == '/' || *p == '-') && p[1] && p[1] != ' ' && p[1] != '\t' && (!p[2] || p[2] == ' ' || p[2] == '\t');
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show)
{
    int u = 0, bad = 0; const char *p; char prog[MAX_PATH] = "";
    for (p = cmd ? cmd : ""; *p; p++) {
        if (*p == ' ' || *p == '\t') continue;
        if (is_switch(p)) {
            char c = p[1] | 0x20;
            if (c == 'u') u = 1; else if (c == 'q') g_quiet = 1; else bad = 1;
            p++;
        } else if (!prog[0]) {          /* the program: "quoted", else up to a following known switch or the end */
            const char *e; int n, q = *p == '"';
            if (q) { p++; for (e = p; *e && *e != '"'; e++) ; }
            else {
                for (e = p; *e; e++)
                    if ((e[0] == ' ' || e[0] == '\t') && is_switch(e + 1) && strchr("uUqQ", e[2])) break;
                while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
            }
            n = (int)(e - p); if (n <= 0 || n >= MAX_PATH) { bad = 1; break; }
            lstrcpynA(prog, p, n + 1);
            p = (q && *e) ? e : e - 1;
        } else bad = 1;
    }
    if (bad || (g_quiet && !prog[0])) {
        say("GFXSETUP.EXE [program.exe]      install the layer for a program\n"
            "GFXSETUP.EXE /u [program.exe]   remove it\n"
            "/q   no questions or messages (the program must be given)", MB_OK | MB_ICONINFORMATION);
        return 2;
    }
    if (!prog[0] && !ask_program(prog, u)) return 1;
    {   char full[MAX_PATH]; char *fp; DWORD n = GetFullPathNameA(prog, MAX_PATH, full, &fp);
        if (n && n < MAX_PATH) lstrcpyA(prog, full); }
    long_path(prog);
    return u ? uninstall(prog) : install(prog);
}
