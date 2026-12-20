/*
 * gfxsetup.c - GFXSETUP.EXE: installs or removes the GfxEx Direct3D 9 layer on Windows 98 + KernelEx-NG.
 *
 *   GFXSETUP.EXE        install: copies gfxd3d9.dll (from the folder GFXSETUP.EXE runs from) to
 *                       <Program Files>\GfxEx\gfxd3d9.dll, sets HKLM\Software\KernelEx\KexNG "D3D9Layer" to that path
 *                       and adds the programs it is meant for (mypal.exe) to HKLM\Software\GfxEx\D3D9 "Programs".
 *   GFXSETUP.EXE /u     remove: deletes "D3D9Layer" (only when it names this layer), the GfxEx\D3D9 key and the DLL.
 *   /q                  no questions or messages (exit code 0 = done).
 *
 * Nothing else is changed: Windows 98's own d3d9.dll stays in place, and programs not listed in "Programs" get it
 * unchanged even when they load the layer. Needs a KernelEx-NG build with the D3D9Layer hook. GUI program (a console
 * program would need a DOS session on Windows 98). Imports KERNEL32, USER32, ADVAPI32 only.
 */
#include <windows.h>

#define KEXKEY  "Software\\KernelEx\\KexNG"
#define GFXKEY  "Software\\GfxEx\\D3D9"
#define TITLE   "GfxEx Direct3D 9 layer"
static const char *const DEFAULT_PROGRAMS[] = { "mypal.exe" };   /* Mypal 78: the shader set gecko_ps14.h translates */

static int g_quiet;

static int say(const char *text, UINT type)
{
    if (g_quiet) return (type & MB_YESNO) ? IDYES : IDOK;
    return MessageBoxA(NULL, text, TITLE, type | MB_SETFOREGROUND);
}

static int is_nt(void)
{
    OSVERSIONINFOA v; v.dwOSVersionInfoSize = sizeof(v);
    return GetVersionExA(&v) && v.dwPlatformId == VER_PLATFORM_WIN32_NT;
}

static int key_exists(const char *path)
{
    HKEY k; if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return 0;
    RegCloseKey(k); return 1;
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

/* <Program Files>\GfxEx (no trailing backslash) */
static int target_dir(char *out)
{
    char pf[MAX_PATH];
    if (!get_sz("Software\\Microsoft\\Windows\\CurrentVersion", "ProgramFilesDir", pf, sizeof(pf)) || !pf[0]) {
        if (!GetWindowsDirectoryA(pf, sizeof(pf))) return 0;
        pf[3] = 0; lstrcatA(pf, "Program Files");                     /* C:\Program Files */
    }
    if (lstrlenA(pf) > MAX_PATH - 32) return 0;
    lstrcpyA(out, pf);
    if (out[lstrlenA(out) - 1] == '\\') out[lstrlenA(out) - 1] = 0;
    lstrcatA(out, "\\GfxEx");
    return 1;
}

/* is name (case-insensitive) one of the ';'-separated entries of list? */
static int listed(const char *list, const char *name)
{
    const char *p = list; int n = lstrlenA(name);
    while (*p) {
        const char *e = p, *t; while (*e && *e != ';' && *e != ',') e++;      /* the layer's separators */
        while (p < e && *p == ' ') p++;
        for (t = e; t > p && t[-1] == ' '; t--) ;
        if (t - p == n && CompareStringA(0x409, NORM_IGNORECASE, p, n, name, n) == CSTR_EQUAL) return 1;
        p = *e ? e + 1 : e;
    }
    return 0;
}

/* same file, also when one path is 8.3 and the other long */
static int same_path(const char *a, const char *b)
{
    char s1[MAX_PATH], s2[MAX_PATH];
    if (!lstrcmpiA(a, b)) return 1;
    return GetShortPathNameA(a, s1, MAX_PATH) && GetShortPathNameA(b, s2, MAX_PATH) && !lstrcmpiA(s1, s2);
}

static int install(void)
{
    char src[MAX_PATH], dir[MAX_PATH], dst[MAX_PATH], prog[1024], cur[MAX_PATH], msg[1600]; char *s = NULL, *p; int i;
    if (is_nt()) {
        say("This setup is for Windows 98 / ME with KernelEx-NG.\n\nOn Windows 2000 / XP nothing was installed.", MB_OK | MB_ICONINFORMATION);
        return 3;
    }
    if (!key_exists("Software\\KernelEx")) {
        say("KernelEx-NG is not installed. Install KernelEx-NG first, then run this setup again.", MB_OK | MB_ICONSTOP);
        return 4;
    }
    if (!GetModuleFileNameA(NULL, src, MAX_PATH - 16)) { say("Could not find GFXSETUP.EXE's own folder.", MB_OK | MB_ICONSTOP); return 5; }
    for (p = src; *p; p++) if (*p == '\\') s = p;
    if (!s) { say("Could not find GFXSETUP.EXE's own folder.", MB_OK | MB_ICONSTOP); return 5; }
    lstrcpyA(s + 1, "gfxd3d9.dll");
    if (GetFileAttributesA(src) == INVALID_FILE_ATTRIBUTES) {
        wsprintfA(msg, "gfxd3d9.dll was not found next to GFXSETUP.EXE:\n%s", src);
        say(msg, MB_OK | MB_ICONSTOP); return 6;
    }
    if (!target_dir(dir)) { say("Could not find the Program Files folder.", MB_OK | MB_ICONSTOP); return 7; }
    wsprintfA(dst, "%s\\gfxd3d9.dll", dir);

    lstrcpyA(prog, "");
    if (!get_sz(GFXKEY, "Programs", prog, sizeof(prog)) && value_exists(GFXKEY, "Programs")) {
        say("HKLM\\Software\\GfxEx\\D3D9 \"Programs\" is not a text value of under 1024 characters.\n"
            "Nothing was changed; fix or delete that value and run this setup again.", MB_OK | MB_ICONSTOP);
        return 10;
    }
    for (i = 0; i < (int)(sizeof(DEFAULT_PROGRAMS) / sizeof(DEFAULT_PROGRAMS[0])); i++)
        if (!listed(prog, DEFAULT_PROGRAMS[i]) && lstrlenA(prog) + lstrlenA(DEFAULT_PROGRAMS[i]) + 2 < (int)sizeof(prog)) {
            if (prog[0] && prog[lstrlenA(prog) - 1] != ';') lstrcatA(prog, ";");
            lstrcatA(prog, DEFAULT_PROGRAMS[i]);
        }

    get_sz(KEXKEY, "D3D9Layer", cur, sizeof(cur));
    wsprintfA(msg, "Install the GfxEx Direct3D 9 layer?\n\n"
                   "  Copy gfxd3d9.dll to %s\n"
                   "  KernelEx-NG \"D3D9Layer\" = that file%s\n"
                   "  Programs that get the layer's translations: %s\n\n"
                   "Close those programs first.",
              dir, cur[0] && !same_path(cur, dst) ? " (replaces another layer)" : "", prog);
    if (say(msg, MB_YESNO | MB_ICONQUESTION) != IDYES) return 1;

    CreateDirectoryA(dir, NULL);
    SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);                     /* a copy from a CD is read-only */
    if (!same_path(src, dst) && !CopyFileA(src, dst, FALSE)) {
        wsprintfA(msg, "Could not copy gfxd3d9.dll to\n%s\n(error %lu). Is a program using it? Close it and try again.", dst, GetLastError());
        say(msg, MB_OK | MB_ICONSTOP); return 8;
    }
    SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
    if (!set_sz(GFXKEY, "Programs", prog) || !set_sz(KEXKEY, "D3D9Layer", dst)) {
        say("Could not write the registry settings.", MB_OK | MB_ICONSTOP); return 9;
    }
    wsprintfA(msg, "Installed.\n\nThe layer is used the next time a listed program starts (%s).\n"
                   "Remove it with GFXSETUP.EXE /u.", prog);
    say(msg, MB_OK | MB_ICONINFORMATION);
    return 0;
}

static int uninstall(void)
{
    char dir[MAX_PATH], dst[MAX_PATH], cur[MAX_PATH], msg[600]; HKEY k; int left = 0;
    if (!target_dir(dir)) { say("Could not find the Program Files folder.", MB_OK | MB_ICONSTOP); return 7; }
    wsprintfA(dst, "%s\\gfxd3d9.dll", dir);
    if (say("Remove the GfxEx Direct3D 9 layer?", MB_YESNO | MB_ICONQUESTION) != IDYES) return 1;
    if (get_sz(KEXKEY, "D3D9Layer", cur, sizeof(cur)) && same_path(cur, dst) &&
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, KEXKEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegDeleteValueA(k, "D3D9Layer"); RegCloseKey(k);
    }
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, GFXKEY);                         /* Software\GfxEx\D3D9 (no subkeys) */
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\GfxEx", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        char sub[64]; DWORD n = sizeof(sub); LONG r = RegEnumKeyExA(k, 0, sub, &n, NULL, NULL, NULL, NULL);
        RegCloseKey(k);
        if (r == ERROR_NO_MORE_ITEMS) RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\GfxEx");
    }
    if (GetFileAttributesA(dst) != INVALID_FILE_ATTRIBUTES) {
        SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
        if (!DeleteFileA(dst)) left = 1;
    }
    {   char log[MAX_PATH]; wsprintfA(log, "%s\\GFXEX_D3D9.LOG", dir); DeleteFileA(log); }
    RemoveDirectoryA(dir);                                              /* only when empty */
    if (left) wsprintfA(msg, "Removed. Programs no longer load the layer.\n\n%s is still in use; delete it after a restart.", dst);
    else lstrcpyA(msg, "Removed.");
    say(msg, MB_OK | MB_ICONINFORMATION);
    return 0;
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show)
{
    int u = 0, bad = 0; const char *p;
    for (p = cmd ? cmd : ""; *p; p++) {
        if (*p == ' ' || *p == '\t') continue;
        if ((*p == '/' || *p == '-') && p[1] && (!p[2] || p[2] == ' ' || p[2] == '\t')) {
            char c = p[1] | 0x20;
            if (c == 'u') u = 1; else if (c == 'q') g_quiet = 1; else bad = 1;
            p++;
        } else { bad = 1; while (p[1] && p[1] != ' ') p++; }
    }
    if (bad) {
        MessageBoxA(NULL, "GFXSETUP.EXE      install the layer\nGFXSETUP.EXE /u   remove it\n/q   no questions or messages",
                    TITLE, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return 2;
    }
    return u ? uninstall() : install();
}
