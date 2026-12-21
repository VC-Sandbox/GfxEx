/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* glcaps: what a Windows 9x/NT machine's OpenGL ICD and D3D9 runtime report. Writes GLCAPS.TXT next to the exe.
   Read-only: creates a hidden window, a GL context and a D3D9 device, prints caps, exits. */
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <d3d9.h>
#include <stdio.h>

static FILE *o;
typedef const char *(WINAPI *PFNWGLGETEXTSTR)(HDC);

static void gl_part(void)
{
    WNDCLASSA wc = {0}; HWND w; HDC dc; HGLRC rc; int pf, i, n;
    PIXELFORMATDESCRIPTOR pfd = {sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
                                 PFD_TYPE_RGBA, 32, 0,0,0,0,0,0, 8, 0, 0,0,0,0,0, 24, 8, 0, PFD_MAIN_PLANE, 0, 0,0,0};
    GLint v[4];
    wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "glcaps";
    wc.style = CS_OWNDC;
    RegisterClassA(&wc);
    w = CreateWindowA("glcaps", "glcaps", WS_POPUP, 0, 0, 64, 64, 0, 0, wc.hInstance, 0);
    dc = GetDC(w);
    n = DescribePixelFormat(dc, 1, sizeof pfd, NULL);
    fprintf(o, "pixel formats: %d\n", n);
    for (i = 1; i <= n; i++) {
        PIXELFORMATDESCRIPTOR d;
        DescribePixelFormat(dc, i, sizeof d, &d);
        if ((d.dwFlags & PFD_SUPPORT_OPENGL) && !(d.dwFlags & PFD_GENERIC_FORMAT))
            fprintf(o, "  pf %d: flags %08lx color %d alpha %d depth %d stencil %d\n", i, d.dwFlags, d.cColorBits,
                    d.cAlphaBits, d.cDepthBits, d.cStencilBits);
    }
    pf = ChoosePixelFormat(dc, &pfd);
    fprintf(o, "chosen pf %d set %d\n", pf, SetPixelFormat(dc, pf, &pfd));
    rc = wglCreateContext(dc);
    fprintf(o, "wglCreateContext %p err %lu\n", (void *)rc, GetLastError());
    if (!rc || !wglMakeCurrent(dc, rc)) { fprintf(o, "no GL context\n"); return; }
    fprintf(o, "GL_VENDOR %s\nGL_RENDERER %s\nGL_VERSION %s\n", glGetString(GL_VENDOR), glGetString(GL_RENDERER),
            glGetString(GL_VERSION));
    fprintf(o, "GL_EXTENSIONS %s\n", glGetString(GL_EXTENSIONS));
    {
        PFNWGLGETEXTSTR f = (PFNWGLGETEXTSTR)wglGetProcAddress("wglGetExtensionsStringARB");
        PFNWGLGETEXTSTR g = (PFNWGLGETEXTSTR)wglGetProcAddress("wglGetExtensionsStringEXT");
        fprintf(o, "WGL_ARB %s\n", f ? f(dc) : "(none)");
        if (g) fprintf(o, "WGL_EXT %s\n", ((const char *(WINAPI *)(void))g)());
    }
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, v); fprintf(o, "MAX_TEXTURE_SIZE %d\n", v[0]);
    glGetIntegerv(GL_MAX_TEXTURE_UNITS_ARB, v); fprintf(o, "MAX_TEXTURE_UNITS %d\n", v[0]);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, v); fprintf(o, "MAX_VIEWPORT %d x %d\n", v[0], v[1]);
    {
        static const char *names[] = {"glCreateShader", "glCreateShaderObjectARB", "glGenFramebuffersEXT",
            "glGenFramebuffers", "glGenProgramsARB", "glGenFragmentShadersATI", "glBindFragmentShaderATI",
            "glSetFragmentShaderConstantATI", "glActiveTextureARB", "glBlendFuncSeparateEXT", "glBlendEquationEXT",
            "wglCreatePbufferARB", "wglBindTexImageARB", "wglMakeContextCurrentARB", "wglSwapIntervalEXT",
            "glPixelDataRangeNV", "glBindBufferARB", "glMapBufferARB", 0};
        for (i = 0; names[i]; i++) fprintf(o, "proc %-32s %p\n", names[i], (void *)wglGetProcAddress(names[i]));
    }
    wglMakeCurrent(0, 0); wglDeleteContext(rc); ReleaseDC(w, dc); DestroyWindow(w);
}

static void d3d_part(void)
{
    typedef IDirect3D9 *(WINAPI *C9)(UINT);
    HMODULE m = LoadLibraryA("d3d9.dll"); C9 c = m ? (C9)GetProcAddress(m, "Direct3DCreate9") : 0;
    IDirect3D9 *d; D3DCAPS9 k; D3DADAPTER_IDENTIFIER9 id; HRESULT hr; D3DDISPLAYMODE dm;
    if (!c || !(d = c(D3D_SDK_VERSION))) { fprintf(o, "no D3D9\n"); return; }
    hr = IDirect3D9_GetAdapterIdentifier(d, 0, 0, &id);
    fprintf(o, "\nD3D9 adapter %s / %s driver %s ver %lu.%lu vendor %04lx dev %04lx\n", id.Description, id.DeviceName,
            id.Driver, (unsigned long)HIWORD(id.DriverVersion.HighPart), (unsigned long)LOWORD(id.DriverVersion.LowPart),
            id.VendorId, id.DeviceId);
    hr = IDirect3D9_GetDeviceCaps(d, 0, D3DDEVTYPE_HAL, &k);
    fprintf(o, "GetDeviceCaps %08lx PS %lx VS %lx PS1xMax %f DevCaps %08lx DevCaps2 %08lx TextureCaps %08lx\n",
            hr, k.PixelShaderVersion, k.VertexShaderVersion, k.PixelShader1xMaxValue, k.DevCaps, k.DevCaps2,
            k.TextureCaps);
    fprintf(o, "MaxTex %lux%lu MaxSimTex %lu MaxStages %lu VSConst %lu NumRTs %lu DeclTypes %08lx Caps2 %08lx\n",
            k.MaxTextureWidth, k.MaxTextureHeight, k.MaxSimultaneousTextures, k.MaxTextureBlendStages,
            k.MaxVertexShaderConst, k.NumSimultaneousRTs, k.DeclTypes, k.Caps2);
    IDirect3D9_GetAdapterDisplayMode(d, 0, &dm);
    {
        static const D3DFORMAT f[] = {D3DFMT_L8, D3DFMT_A8, D3DFMT_A8L8, D3DFMT_X8R8G8B8, D3DFMT_A8R8G8B8, D3DFMT_R5G6B5,
                                      D3DFMT_UYVY, D3DFMT_YUY2, (D3DFORMAT)MAKEFOURCC('Y','V','1','2')};
        static const char *fn[] = {"L8", "A8", "A8L8", "X8R8G8B8", "A8R8G8B8", "R5G6B5", "UYVY", "YUY2", "YV12"};
        int i;
        for (i = 0; i < 9; i++)
            fprintf(o, "fmt %-9s tex %08lx rt %08lx surf->disp %08lx\n", fn[i],
                    IDirect3D9_CheckDeviceFormat(d, 0, D3DDEVTYPE_HAL, dm.Format, 0, D3DRTYPE_TEXTURE, f[i]),
                    IDirect3D9_CheckDeviceFormat(d, 0, D3DDEVTYPE_HAL, dm.Format, D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, f[i]),
                    IDirect3D9_CheckDeviceFormatConversion(d, 0, D3DDEVTYPE_HAL, f[i], dm.Format));
    }
    IDirect3D9_Release(d);
}

static FILE *open_out(const char *name, const char *mode)
{   /* <name> next to the exe */
    char p[MAX_PATH], *s = NULL, *q;
    if (!GetModuleFileNameA(NULL, p, MAX_PATH - 16)) return NULL;
    for (q = p; *q; q++) if (*q == '\\') s = q;
    lstrcpyA(s ? s + 1 : p, name);
    return fopen(p, mode);
}

int main(void)
{
    o = open_out("GLCAPS.TXT", "w");
    if (!o) return 1;
    gl_part(); fflush(o);
    d3d_part();
    fclose(o);
    return 0;
}
