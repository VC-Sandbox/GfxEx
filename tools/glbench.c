/* Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only */
/* glbench: cost of the video part of compositing, GPU (GL 1.3 + ATI_fragment_shader) vs software.
   Per frame: a new YV12 frame (W x H) -> RGB -> scaled to the window (OW x OH) -> on screen.
     GPU: 3 x glTexSubImage2D (L8 planes) + ATI_fragment_shader YCbCr->RGB + scaled quad + SwapBuffers
     SW1: C YCbCr->RGB at source size + C bilinear scale + SetDIBitsToDevice   (what Basic compositing does)
     SW2: C YCbCr->RGB at source size + StretchDIBits (GDI, nearest)
   CPU use is measured with an idle-priority counting thread (Win98 has no GetThreadTimes):
   cpu% = 100 * (1 - loops during test / loops when idle).
   Usage: GLBENCH.EXE <W> <H> <OW> <OH> <fps> <secs>  -> appends to GLBENCH.TXT next to the exe
   fps 0 = as fast as possible (throughput). */
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *o;
static volatile LONG g_stop, g_count_on;
static volatile unsigned long long g_loops;
static int W, H, OW, OH, FPS, SECS;
static unsigned char *Y, *U, *V;
static unsigned int *rgb, *scaled;

static DWORD WINAPI idle_thread(LPVOID p)
{
    (void)p;
    while (!g_stop) { if (g_count_on) g_loops++; }
    return 0;
}

static double now_ms(void)
{
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

static void make_frame(int n)
{   /* moving gradient + colour bars, every byte rewritten each frame */
    int x, y, cw = W / 2, ch = H / 2;
    for (y = 0; y < H; y++) { unsigned char *r = Y + y * W; for (x = 0; x < W; x++) r[x] = (unsigned char)(16 + ((x + y + n * 4) & 0xff) * 219 / 255); }
    for (y = 0; y < ch; y++) for (x = 0; x < cw; x++) {
        int bar = ((x + n) * 8 / cw) & 7;
        static const unsigned char bu[8] = {128, 16, 166, 54, 202, 90, 240, 128}, bv[8] = {128, 146, 16, 34, 222, 240, 110, 128};
        U[y * cw + x] = bu[bar]; V[y * cw + x] = bv[bar];
    }
}

/* ---- software path ---- */
static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void sw_convert(void)
{   /* BT.601 limited range, 16.16 fixed point */
    int x, y, cw = W / 2;
    for (y = 0; y < H; y++) {
        const unsigned char *yr = Y + y * W, *ur = U + (y / 2) * cw, *vr = V + (y / 2) * cw;
        unsigned int *d = rgb + y * W;
        for (x = 0; x < W; x++) {
            int yy = (yr[x] - 16) * 76309, u = ur[x / 2] - 128, v = vr[x / 2] - 128;
            int r = (yy + 104597 * v) >> 16, g = (yy - 25675 * u - 53279 * v) >> 16, b = (yy + 132201 * u) >> 16;
            d[x] = (clamp255(r) << 16) | (clamp255(g) << 8) | clamp255(b);
        }
    }
}
static void sw_scale(void)
{   /* bilinear, 16.16 */
    int x, y; unsigned int sx = ((unsigned)(W - 1) << 16) / (OW > 1 ? OW - 1 : 1), sy = ((unsigned)(H - 1) << 16) / (OH > 1 ? OH - 1 : 1);
    for (y = 0; y < OH; y++) {
        unsigned int fy = y * sy, y0 = fy >> 16, wy = (fy >> 8) & 0xff; const unsigned int *r0 = rgb + y0 * W, *r1 = r0 + (y0 + 1 < (unsigned)H ? W : 0);
        unsigned int *d = scaled + y * OW;
        for (x = 0; x < OW; x++) {
            unsigned int fx = x * sx, x0 = fx >> 16, wx = (fx >> 8) & 0xff, x1 = x0 + 1 < (unsigned)W ? x0 + 1 : x0;
            unsigned int a = r0[x0], b = r0[x1], c = r1[x0], e = r1[x1];
            unsigned int rb = (((a & 0xff00ff) * (256 - wx) + (b & 0xff00ff) * wx) >> 8) & 0xff00ff;
            unsigned int gg = (((a & 0x00ff00) * (256 - wx) + (b & 0x00ff00) * wx) >> 8) & 0x00ff00;
            unsigned int rb2 = (((c & 0xff00ff) * (256 - wx) + (e & 0xff00ff) * wx) >> 8) & 0xff00ff;
            unsigned int gg2 = (((c & 0x00ff00) * (256 - wx) + (e & 0x00ff00) * wx) >> 8) & 0x00ff00;
            unsigned int t = rb | gg, t2 = rb2 | gg2;
            d[x] = ((((t & 0xff00ff) * (256 - wy) + (t2 & 0xff00ff) * wy) >> 8) & 0xff00ff) |
                   ((((t & 0x00ff00) * (256 - wy) + (t2 & 0x00ff00) * wy) >> 8) & 0x00ff00);
        }
    }
}

/* ---- GL path ---- */
static PFNGLACTIVETEXTUREARBPROC pActiveTexture;
static PFNGLMULTITEXCOORD2FARBPROC pMultiTexCoord2f;
static PFNGLGENFRAGMENTSHADERSATIPROC pGenFS;
static PFNGLBINDFRAGMENTSHADERATIPROC pBindFS;
static PFNGLBEGINFRAGMENTSHADERATIPROC pBeginFS;
static PFNGLENDFRAGMENTSHADERATIPROC pEndFS;
static PFNGLSAMPLEMAPATIPROC pSampleMap;
static PFNGLCOLORFRAGMENTOP2ATIPROC pColorOp2;
static PFNGLCOLORFRAGMENTOP3ATIPROC pColorOp3;
static PFNGLALPHAFRAGMENTOP1ATIPROC pAlphaOp1;
static PFNGLSETFRAGMENTSHADERCONSTANTATIPROC pSetConst;
typedef BOOL (WINAPI *PFNSWAPINT)(int);

static int pot(int v) { int p = 1; while (p < v) p <<= 1; return p; }

static int gl_setup(HDC dc, GLuint tex[3])
{
    PIXELFORMATDESCRIPTOR pfd = {sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32,
                                 0,0,0,0,0,0, 0, 0, 0,0,0,0,0, 0, 0, 0, PFD_MAIN_PLANE, 0, 0,0,0};
    HGLRC rc; int i; GLuint fs; PFNSWAPINT si;
    SetPixelFormat(dc, ChoosePixelFormat(dc, &pfd), &pfd);
    rc = wglCreateContext(dc);
    if (!rc || !wglMakeCurrent(dc, rc)) return 0;
#define GP(v, n) v = (void *)wglGetProcAddress(n)
    GP(pActiveTexture, "glActiveTextureARB"); GP(pMultiTexCoord2f, "glMultiTexCoord2fARB");
    GP(pGenFS, "glGenFragmentShadersATI"); GP(pBindFS, "glBindFragmentShaderATI"); GP(pBeginFS, "glBeginFragmentShaderATI");
    GP(pEndFS, "glEndFragmentShaderATI"); GP(pSampleMap, "glSampleMapATI"); GP(pColorOp2, "glColorFragmentOp2ATI");
    GP(pColorOp3, "glColorFragmentOp3ATI"); GP(pAlphaOp1, "glAlphaFragmentOp1ATI"); GP(pSetConst, "glSetFragmentShaderConstantATI");
    if (!pGenFS || !pSampleMap || !pColorOp3) { fprintf(o, "no ATI_fragment_shader procs\n"); return 0; }
    si = (PFNSWAPINT)wglGetProcAddress("wglSwapIntervalEXT");
    if (si) si(0);
    glGenTextures(3, tex);
    for (i = 0; i < 3; i++) {
        int w = i ? W / 2 : W, h = i ? H / 2 : H;
        pActiveTexture(GL_TEXTURE0_ARB + i);
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8, pot(w), pot(h), 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
        glEnable(GL_TEXTURE_2D);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* BT.601: rgb = 1.164(Y-16/255) + U'(0,-0.391,2.018) + V'(1.596,-0.813,0); U' = U-0.5. ATI constants are [0,1]:
       everything is divided by 4 and the last op uses GL_4X_BIT_ATI. */
    fs = pGenFS(1);
    pBindFS(fs);
    pBeginFS();
    pSampleMap(GL_REG_0_ATI, GL_TEXTURE0_ARB, GL_SWIZZLE_STR_ATI);
    pSampleMap(GL_REG_1_ATI, GL_TEXTURE1_ARB, GL_SWIZZLE_STR_ATI);
    pSampleMap(GL_REG_2_ATI, GL_TEXTURE2_ARB, GL_SWIZZLE_STR_ATI);
    /* r3 = (Y - c0) */
    pColorOp2(GL_SUB_ATI, GL_REG_3_ATI, GL_NONE, GL_NONE, GL_REG_0_ATI, GL_NONE, GL_NONE, GL_CON_0_ATI, GL_NONE, GL_NONE);
    /* r3 = r3 * c1 (1.164/4) */
    pColorOp2(GL_MUL_ATI, GL_REG_3_ATI, GL_NONE, GL_NONE, GL_REG_3_ATI, GL_NONE, GL_NONE, GL_CON_1_ATI, GL_NONE, GL_NONE);
    /* r3 += (U-0.5) * c2 (0,0,2.018/4) */
    pColorOp3(GL_MAD_ATI, GL_REG_3_ATI, GL_NONE, GL_NONE, GL_REG_1_ATI, GL_NONE, GL_BIAS_BIT_ATI, GL_CON_2_ATI, GL_NONE, GL_NONE, GL_REG_3_ATI, GL_NONE, GL_NONE);
    /* r3 += -(U-0.5) * c3 (0,0.391/4,0) */
    pColorOp3(GL_MAD_ATI, GL_REG_3_ATI, GL_NONE, GL_NONE, GL_REG_1_ATI, GL_NONE, GL_BIAS_BIT_ATI | GL_NEGATE_BIT_ATI, GL_CON_3_ATI, GL_NONE, GL_NONE, GL_REG_3_ATI, GL_NONE, GL_NONE);
    /* r3 += (V-0.5) * c4 (1.596/4,0,0) */
    pColorOp3(GL_MAD_ATI, GL_REG_3_ATI, GL_NONE, GL_NONE, GL_REG_2_ATI, GL_NONE, GL_BIAS_BIT_ATI, GL_CON_4_ATI, GL_NONE, GL_NONE, GL_REG_3_ATI, GL_NONE, GL_NONE);
    /* r0 = sat(4 * (r3 - (V-0.5) * c5 (0,0.813/4,0))) */
    pColorOp3(GL_MAD_ATI, GL_REG_0_ATI, GL_NONE, GL_4X_BIT_ATI | GL_SATURATE_BIT_ATI, GL_REG_2_ATI, GL_NONE, GL_BIAS_BIT_ATI | GL_NEGATE_BIT_ATI, GL_CON_5_ATI, GL_NONE, GL_NONE, GL_REG_3_ATI, GL_NONE, GL_NONE);
    pAlphaOp1(GL_MOV_ATI, GL_REG_0_ATI, GL_NONE, GL_ONE, GL_NONE, GL_NONE);
    pEndFS();
    {
        static const float c0[4] = {16.f / 255, 16.f / 255, 16.f / 255, 0}, c1[4] = {1.164f / 4, 1.164f / 4, 1.164f / 4, 0},
            c2[4] = {0, 0, 2.018f / 4, 0}, c3[4] = {0, 0.391f / 4, 0, 0}, c4[4] = {1.596f / 4, 0, 0, 0}, c5[4] = {0, 0.813f / 4, 0, 0};
        pSetConst(GL_CON_0_ATI, c0); pSetConst(GL_CON_1_ATI, c1); pSetConst(GL_CON_2_ATI, c2);
        pSetConst(GL_CON_3_ATI, c3); pSetConst(GL_CON_4_ATI, c4); pSetConst(GL_CON_5_ATI, c5);
    }
    glEnable(GL_FRAGMENT_SHADER_ATI);
    glViewport(0, 0, OW, OH);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 1, 1, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    { GLenum e = glGetError(); fprintf(o, "gl setup error %04x\n", e); }
    return 1;
}

static void gl_frame(GLuint tex[3], HDC dc)
{
    int i; float sy = (float)H / pot(H), sx = (float)W / pot(W), csx = (float)(W / 2) / pot(W / 2), csy = (float)(H / 2) / pot(H / 2);
    for (i = 0; i < 3; i++) {
        pActiveTexture(GL_TEXTURE0_ARB + i);
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, i ? W / 2 : W, i ? H / 2 : H, GL_LUMINANCE, GL_UNSIGNED_BYTE, i == 0 ? Y : i == 1 ? U : V);
    }
    glBegin(GL_QUADS);
    pMultiTexCoord2f(GL_TEXTURE0_ARB, 0, 0); pMultiTexCoord2f(GL_TEXTURE1_ARB, 0, 0); pMultiTexCoord2f(GL_TEXTURE2_ARB, 0, 0); glVertex2f(0, 0);
    pMultiTexCoord2f(GL_TEXTURE0_ARB, sx, 0); pMultiTexCoord2f(GL_TEXTURE1_ARB, csx, 0); pMultiTexCoord2f(GL_TEXTURE2_ARB, csx, 0); glVertex2f(1, 0);
    pMultiTexCoord2f(GL_TEXTURE0_ARB, sx, sy); pMultiTexCoord2f(GL_TEXTURE1_ARB, csx, csy); pMultiTexCoord2f(GL_TEXTURE2_ARB, csx, csy); glVertex2f(1, 1);
    pMultiTexCoord2f(GL_TEXTURE0_ARB, 0, sy); pMultiTexCoord2f(GL_TEXTURE1_ARB, 0, csy); pMultiTexCoord2f(GL_TEXTURE2_ARB, 0, csy); glVertex2f(0, 1);
    glEnd();
    SwapBuffers(dc);
}

static HWND make_window(const char *title)
{
    WNDCLASSA wc = {0}; RECT r = {0, 0, 0, 0}; HWND w;
    wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "glbench"; wc.style = CS_OWNDC;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);
    r.right = OW; r.bottom = OH;
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    w = CreateWindowA("glbench", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
    SetForegroundWindow(w);
    return w;
}

static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

/* runs mode for SECS seconds; returns loops of the idle thread */
static void run_mode(int mode, double base_rate)
{
    char title[64]; HWND w; HDC dc; GLuint tex[3]; int n = 0; double t0, t1, next, work = 0, worst = 0, tc = 0, ts = 0, tb = 0, tm = 0, q;
    BITMAPINFO bi; unsigned long long l0;
    sprintf(title, "glbench %s", mode == 0 ? "GPU" : mode == 1 ? "SW1" : "SW2");
    w = make_window(title); dc = GetDC(w);
    memset(&bi, 0, sizeof bi); bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    if (mode == 0 && !gl_setup(dc, tex)) { fprintf(o, "GPU setup failed\n"); DestroyWindow(w); return; }
    pump(); Sleep(500); pump();
    l0 = g_loops; g_count_on = 1;
    t0 = now_ms(); next = t0;
    while ((t1 = now_ms()) - t0 < SECS * 1000.0) {
        double f0 = now_ms(), f1;
        make_frame(n); q = now_ms(); tm += q - f0;
        if (mode == 0) { gl_frame(tex, dc); tb += now_ms() - q; }
        else if (mode == 1) {
            sw_convert(); tc += now_ms() - q; q = now_ms(); sw_scale(); ts += now_ms() - q; q = now_ms();
            bi.bmiHeader.biWidth = OW; bi.bmiHeader.biHeight = -OH;
            SetDIBitsToDevice(dc, 0, 0, OW, OH, 0, 0, 0, OH, scaled, &bi, DIB_RGB_COLORS); tb += now_ms() - q;
        } else {
            sw_convert(); tc += now_ms() - q; q = now_ms();
            bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
            SetStretchBltMode(dc, COLORONCOLOR);
            StretchDIBits(dc, 0, 0, OW, OH, 0, 0, W, H, rgb, &bi, DIB_RGB_COLORS, SRCCOPY); tb += now_ms() - q;
        }
        f1 = now_ms(); work += f1 - f0; if (f1 - f0 > worst) worst = f1 - f0;
        n++;
        pump();
        if (FPS) { next += 1000.0 / FPS; while (now_ms() < next) Sleep(1); }
    }
    if (mode == 0) glFinish();
    t1 = now_ms(); g_count_on = 0;
    {
        double rate = (double)(g_loops - l0) / (t1 - t0);
        double cpu = 100.0 * (1.0 - rate / base_rate);
        fprintf(o, "%-3s %dx%d -> %dx%d fps-target %2d: frames %d in %.0f ms = %.1f fps; work/frame avg %.2f ms worst %.2f ms; "
                   "cpu %.1f%%; per frame: make %.2f convert %.2f scale %.2f gpu/blit %.2f ms\n", title + 8, W, H, OW, OH, FPS, n, t1 - t0,
                n * 1000.0 / (t1 - t0), work / n, worst, cpu, tm / n, tc / n, ts / n, tb / n);
    }
    if (mode == 0) { HGLRC rc = wglGetCurrentContext(); wglMakeCurrent(0, 0); wglDeleteContext(rc); }
    ReleaseDC(w, dc); DestroyWindow(w); pump();
}

static FILE *open_out(const char *name, const char *mode)
{   /* <name> next to the exe */
    char p[MAX_PATH], *s = NULL, *q;
    if (!GetModuleFileNameA(NULL, p, MAX_PATH - 16)) return NULL;
    for (q = p; *q; q++) if (*q == '\\') s = q;
    lstrcpyA(s ? s + 1 : p, name);
    return fopen(p, mode);
}

int main(int argc, char **argv)
{
    HANDLE th; double base, t0; unsigned long long l0; int i, n; double mk;
    if (argc < 7) return 1;
    W = atoi(argv[1]); H = atoi(argv[2]); OW = atoi(argv[3]); OH = atoi(argv[4]); FPS = atoi(argv[5]); SECS = atoi(argv[6]);
    o = open_out("GLBENCH.TXT", "a");
    if (!o) return 2;
    Y = malloc(W * H); U = malloc(W * H / 4); V = malloc(W * H / 4); rgb = malloc(W * H * 4); scaled = malloc(OW * OH * 4);
    th = CreateThread(0, 0, idle_thread, 0, 0, 0);
    SetThreadPriority(th, THREAD_PRIORITY_IDLE);
    Sleep(300);
    /* baseline: idle loops per ms with nothing else running */
    l0 = g_loops; g_count_on = 1; t0 = now_ms(); Sleep(2000); g_count_on = 0;
    base = (double)(g_loops - l0) / (now_ms() - t0);
    /* cost of making a frame alone (part of every mode, not of compositing) */
    t0 = now_ms(); n = 30; for (i = 0; i < n; i++) make_frame(i); mk = (now_ms() - t0) / n;
    fprintf(o, "---- %dx%d -> %dx%d fps %d secs %d; idle loops/ms %.0f; make_frame %.2f ms\n", W, H, OW, OH, FPS, SECS, base, mk);
    fflush(o);
    for (i = 0; i < 3; i++) { run_mode(i, base); fflush(o); }
    g_stop = 1; WaitForSingleObject(th, 2000);
    fclose(o);
    return 0;
}
