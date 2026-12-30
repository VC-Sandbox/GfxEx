# GfxEx design notes

**This file is the plan from before the code (December 2026), with its measurements.** What was built, and how it works today, is in
[HOW-IT-WORKS.md](HOW-IT-WORKS.md). Differences: Chromium came instead of a UXP browser; shaders are evaluated instead of compiled (section 6 expected a compiler);
framebuffers are drawn in the back buffer instead of pbuffers; Minecraft 1.13 and 1.14 start, 1.16.5 was not tried.

Starting point: Basilisk (UXP, Gecko-based) on Windows 98 SE + KernelEx-NG, on a Mobility Radeon 9000 (R250) with
the last Windows 98 Catalyst driver (2004). The same analysis applies to other R200-family cards. This file records
what was measured and why the design looks the way it does.

## 1. What the driver offers (tools/glcaps.c)

| | |
|---|---|
| OpenGL ICD | `ATIO9XXX.DLL`, `GL_VERSION 1.3.4067 Win9x Release` |
| Shading | `GL_ATI_fragment_shader` (= Direct3D ps_1_4: 6 texture units, 2 phases x 8 instructions, constants 0..1, range +-8), `GL_ARB_vertex_program`, `GL_EXT_vertex_shader` |
| Missing | GLSL (`glCreateShader` absent), ARB_fragment_program, framebuffer objects (`glGenFramebuffersEXT` absent) |
| Useful | ARB_multitexture (6 units), EXT_texture_rectangle, ARB_vertex_buffer_object, EXT_blend_func_separate/minmax/subtract, ARB_occlusion_query, WGL_ARB_pbuffer, WGL_ARB_render_texture, WGL_ARB_make_current_read, WGL_EXT_swap_control |
| Limits | max texture 2048, viewport 2048x2048 |
| Direct3D | that machine had DirectX 6.1 only. Basilisk's ANGLE (libGLESv2 imports d3d9.dll) cannot load there |

## 2. Why not Direct3D 9 / ANGLE (for UXP; Mypal 78 changed this - see section 2a)

- UXP has no Direct3D 9 compositor. Compositing on Windows is D3D11, OpenGL through WGL (desktop GL, not ANGLE), or
  Basic (CPU). ANGLE is used only for WebGL, which normal YouTube playback does not use.
- The ANGLE bundled with Basilisk (2.1.0) requires pixel shader 3.0 (`cmp PixelShaderVersion, 0xFFFF0300`), not 2.0.
  A D3D9 layer would have to turn ps_3_0 into ps_1_4: 16 samplers -> 6, 224 constants -> 8, loops, IEEE floats.
- Result: no gain for YouTube from a D3D9 layer. OpenGL is the route that reaches the compositor.

## 2a. Route B (chosen first, 2026-12-19): a d3d9.dll layer for Mypal 78's Direct3D 9 compositor

Mypal 78 (Firefox ESR 78 base) has a Direct3D 9 compositor and tries it **by default** (no prefs). On the real PC with
DirectX 6.1 it failed at "[D3D9] Failed to load symbols" (no d3d9.dll). After installing DirectX 9.0c (December 2006
redistributable, the last one for Windows 98) and restarting, it fails at exactly one place:
"[D3D9] insufficient capabilities".

Mypal 78's `DeviceManagerD3D9::VerifyCaps` (xul.dll, decoded from the D3DCAPS9 offsets) and the test PC's caps
(KernelEx-NG probes/d3d9caps.c, `ati3d2ag.dll` 4.14.1.4011):

| Check | Needs | Radeon 9000 (Win98 driver) |
|---|---|---|
| DevCaps TEXTUREVIDEOMEMORY | yes | yes |
| PrimitiveMiscCaps CULLNONE | yes | yes |
| SrcBlendCaps ZERO/ONE/SRCCOLOR, DestBlendCaps INVSRCALPHA | yes | yes |
| RasterCaps SCISSORTEST | yes | yes |
| TextureCaps ALPHA, not SQUAREONLY; POW2 only with NONPOW2CONDITIONAL | yes | yes (both bits set) |
| TextureFilterCaps MIN/MAG LINEAR, TextureAddressCaps CLAMP | yes | yes |
| min(MaxTextureWidth, Height) >= 1024 | yes | 2048 |
| **VertexShaderVersion >= 2.0** | yes | **1.1** |
| **PixelShaderVersion >= 2.0** | yes | **1.4** |
| Caps2 DYNAMICTEXTURES (optional) | - | yes |

Also measured: HAL device with hardware and with software vertex processing, A8R8G8B8 render-target textures,
6 simultaneous textures, 8 blend stages, PixelShader1xMaxValue 8, MaxStreams 12; no Direct3DCreate9Ex (9x runtime).

So the layer has one gap to close. Plan:
1. A `d3d9.dll` wrapper (plugged in like `OpenGLLayer`, via a KernelEx-NG setting; Windows 98's real d3d9.dll stays
   in SYSTEM) that forwards to the real runtime and reports VS/PS 2.0. Superseded at the first release: the layer is
   installed as `d3d9.dll` in the program's own folder, which works on every Windows version (README).
2. Vertex shaders: create the device with software vertex processing (the D3D9 runtime runs vs_2_0 on the CPU; the
   compositor draws a few quads per frame).
3. Pixel shaders: Mypal's compositor ships a fixed set of precompiled ps_2_0 shaders (RGB/RGBA x opacity, YCbCr,
   component alpha, solid colour, masks). Translate each to ps_1_4 (6 textures, 2 phases, range +-8); the YCbCr
   conversion is already proven to fit (section 4/5). What does not fit must fail cleanly.
4. Stage 1 = report 2.0 and log every CreatePixelShader/CreateVertexShader (bytecode dump) to see the exact set.
5. Gate: about:support shows the D3D9 compositor; pages and video draw correctly; 30 min stable; KEXPROF shows the
   compositor's CPU share (Skia bilinear scaling ~40% of the main process during 480p video, the 16-bit GDI blit ~16%,
   YUV->RGB ~5%) gone.

Note: the DirectX 9.0c setup itself crashed in its Managed DirectX step on that PC under KernelEx-NG b208 (the .NET
Framework module rules told .NET 2.0 "Windows XP" inside a Windows 98 program); fixed in KernelEx-NG (kexver profile
15). The DirectX core runtime was installed before that step.

## 3. What Gecko's OpenGL compositor needs (UXP source)

- Switched on by the user: `layers.prefer-opengl=true` and `layers.acceleration.force=true`. ATI is on Gecko's
  "OpenGL layers discouraged" list, hence force.
- GLContextWGL: plain `wglCreateContext` is enough (`wglCreateContextAttribsARB` is optional).
- GLContext requires the GL 2.0 core API as "core symbols" (about 150 entry points, `gfx/gl/GLContext.cpp`):
  - shader and program objects, generic vertex attributes, `glUniform*`;
  - `glBlendFuncSeparate`, `glStencil*Separate`, buffer objects.
- CompositorOGL::Initialize tests an FBO with a NPOT or rectangle colour texture and fails without it
  (`FEATURE_FAILURE_OPENGL_NO_TEXTURE_TARGET`).
- Shaders are generated GLSL (`gfx/layers/opengl/OGLShaderProgram.cpp`):
  - RGBA/RGB/BGRA texture x opacity, YCbCr (3 planes + colour matrix), NV12, component alpha, masks, solid colour;
  - rarely: blur, colour matrix, DEAA.

  The vertex shader indexes a uniform array with an attribute value (ARB_vertex_program has ARL).
- Without a layer, forcing the OpenGL compositor made Basilisk crash about 3.5 s after start (null read in xul.dll;
  cause not proven, consistent with context creation failing on the missing GL 2.0 symbols).

## 4. Which shaders fit ATI_fragment_shader (ps_1_4)

| Compositor shader | Texture reads | ALU | Fits? |
|---|---|---|---|
| RGBA x opacity | 1 | 1 | yes |
| RGB x opacity, alpha = opacity | 1 | 2 | yes |
| Solid colour (+ mask) | 0-1 | 0-1 | yes |
| + mask (projective coords, `GL_SWIZZLE_STQ_DQ_ATI`) | +1 | +1 | yes |
| YCbCr -> RGB x opacity | 3 | ~6 (constants scaled by 1/4, `GL_4X_BIT_ATI`) | yes (proven, tools/glbench.c) |
| YCbCr + mask | 4 | ~7 | yes |
| Component alpha (two outputs) | 2 (+1) | 4-6 | 2 passes |
| Blur, colour matrix (division), advanced blend modes | - | - | no: must fail cleanly |

## 5. GPU vs software (tools/glbench.c)

Each frame: a new YV12 frame -> RGB -> scaled to the window -> on screen, paced at 30 fps. CPU use comes from an
idle-priority counting thread (Windows 98 has no per-thread CPU times). The per-frame numbers exclude the synthetic
frame generator, which stands in for the decoder.

| Video -> window | GPU | SW1: C convert / C bilinear / SetDIBitsToDevice | SW2: C convert / StretchDIBits (nearest) |
|---|---|---|---|
| 640x360 -> 854x480 | 2.8-3.3 ms | 20.1 (4.6 / 11.2 / 4.4) | 8.8 (4.6 / 4.2) |
| 854x480 -> 854x480 | 2.6 ms | 23.7 (8.2 / 11.3 / 4.2) | 12.5 (8.2 / 4.3) |
| 1280x720 -> 1280x720 | 6.7 ms | 57.7 (19.6 / 25.6 / 12.4), 15 fps | 31.7 (19.1 / 12.6), 25 fps |
| 640x360 -> 1400x788 | 1.1 ms | 47.1 (4.8 / 30.9 / 11.4), 20 fps | 35.4 (4.6 / 30.8), 27 fps |

- Unpaced GPU throughput: 208 fps at 360p -> 854x480 and 67 fps at 720p (the latter mostly upload, 1.4 MB per frame).
- The software paths are plain C; a browser's SIMD code is perhaps 2-3x faster on convert and scale. The blit to
  the screen stays in any software path and disappears in the GPU path.

## 6. What the layer consists of (estimate)

| Part | Size |
|---|---|
| Pass-through: GL 1.1 + WGL forwarded to the system OPENGL32 / driver | ~1k lines |
| GL 2.0 shader API: objects, uniforms, attribute locations, generic attributes -> ARB_vertex_program, `*Separate` | ~2-3k |
| GLSL-subset compiler: Gecko's generated GLSL ES -> ARB_vertex_program + ATI_fragment_shader (2-pass where needed) | ~4-6k |
| FBO emulation on WGL_ARB_pbuffer (+ copies into rectangle textures) | ~1.5-2.5k |
| Total | ~9-14k lines |

## 7. Risks

1. Gecko's Windows OpenGL compositor is unsupported upstream. **Confirmed 2026-12-19:** UXP's OpenGL compositor
   crashes on Windows at its first WGL initialisation (worker-only helper called on the compositor thread), with any
   driver, Mesa 4.5 included. Until UXP fixes it, the browser gate cannot pass. See
   [UXP-WGL-COMPOSITOR-CRASH.md](UXP-WGL-COMPOSITOR-CRASH.md).
2. A 2004 Windows 98 ICD under a browser's load (many textures, several contexts, pbuffers) may be unstable.
   Measured (2026-12-19, Radeon 9000 ICD): its wglChoosePixelFormatARB (and likely every WGL extension entry)
   jumps to address 0 on a thread that never had a GL context current; it works with a context current or after
   wglMakeCurrent(0,0) on a thread that had one. Mypal 78 makes that call from such a thread (WebGL setup) and
   crashes. The layer must make a hidden context current on the calling thread before forwarding WGL extension
   calls.
3. Colour matrix, blur and advanced blend modes cannot fit ps_1_4. They must fail cleanly.
4. VRAM is 32-64 MB. A full-window layer at 1400x1050 is about 6 MB.

## 8. Phase 2: OpenGL 2.0 compatibility for games

After the browser prototype passes, the OpenGL layer grows from "the shaders one browser generates" to "OpenGL 2.0 as games use
it". The same translator does the work, but it must now handle arbitrary GLSL 1.10. Each shader gets one of three
outcomes, decided at link time and logged:

1. **Translated to the hardware** (fast).
2. **Emulated** (slower, or lower quality, say which).
3. **Refused** clearly: link fails with an info log naming the reason, so a game that has a fallback path uses it.

### 8.1 Per-shader translate-or-fallback

| Stage | Hardware target | Fallback |
|---|---|---|
| GLSL 1.10 vertex shader | ARB_vertex_program in hardware (R200: vs_1_1 class, ~128 instructions, A0 relative addressing, **no branches or loops**). Constant-bound loops are unrolled; uniform-based branches are specialised per value where few | **CPU vertex processing** (an interpreter or a small x87 JIT; no SSE assumed). Transformed vertices go to the card as fixed-function clip-space input. Costs CPU, but always works for any vertex shader |
| GLSL 1.10 fragment shader | ATI_fragment_shader: 6 textures, 2 phases x 8 ALU, one level of dependent reads, 8 constants in 0..1 (wider ranges with shift modifiers), range +-8 | **Multipass** when it splits into passes that each fit, with 8-bit intermediate targets. Lookup textures stand in for functions the hardware lacks: normalisation cube map, rcp, pow, exp |
| Fragment shader that fits nowhere | - | **Refused** (link error with reason). No per-pixel software rasteriser: too slow on this class of CPU to be useful |

Fragment features with no R200 equivalent:
- **Exact or near-exact emulation:** `discard` (texkill), `normalize` (cube map), `pow` with a constant exponent
  (lookup), `clamp`/`mix`/`step` (cmp/cnd/lrp), `texture2DProj` (projective sample map).
- **Approximate, logged:** general `pow`/`exp`/`log`, division (lookup + one refinement, 8-10 bits), `dFdx`/`dFdy`
  (none in hardware; constant 0 or neighbour sampling only in special cases).
- **Refused:** loops with a non-constant bound, dynamic indexing into arrays, more than 6 distinct textures in
  one pass that will not split, `gl_FragCoord`-heavy maths needing more than +-8 range.

### 8.2 Missing GL 2.0 features (driver extension list checked with tools/glcaps.c)

| GL 2.0 feature | R200 driver has | GfxEx plan |
|---|---|---|
| Framebuffer objects (EXT_fbo, used by nearly every 2.0 game) | none | pbuffers (WGL_ARB_pbuffer) + copy into the texture; POT render-to-texture direct (WGL_ARB_render_texture). Slower than real FBOs; depth/stencil attachments only as pbuffer depth |
| NPOT textures | EXT_texture_rectangle only | rectangle textures with coordinate scaling in the translated shader; no mipmaps / REPEAT on NPOT, so pad to POT when a game needs them |
| Float textures / float render targets (HDR, deferred shading) | none | float textures stored as RGBA8 or 16-bit packed with clamping, logged. **No float render targets**: HDR is clamped to 0..1, deferred G-buffers lose precision; usually not usable |
| Multiple render targets (draw_buffers) | none | one pass per target (re-runs the shader); 2-4 targets only, slow |
| Depth textures / shadow compare | none | depth packed into RGBA8 in an extra pass; 8-16 bit shadow maps with visible acne; refuse `sampler2DShadow` when that is not good enough |
| Two-sided stencil (StencilFuncSeparate) | none | two passes with face culling (stencil shadow volumes: works, slower) |
| Point sprites | none | expanded to quads on the CPU or in the vertex program |
| Separate blend equation | blend_func_separate only | exact where equations match; otherwise refuse/approximate |
| Occlusion queries, VBOs, 3D textures | yes | pass through |

### 8.3 Which games can work on R200-class hardware

Honest classes, before any measurement:

- **Likely to work:**
  - games that need "OpenGL 2.0" mostly for VBOs, FBOs or NPOT and use short shaders: sprite and 2D engines, tinting,
    palette or simple colour effects;
  - simple 3D with per-vertex lighting;
  - games that check the GL 2.0 version but still have a fixed-function or ARB-program path.
- **Possible, slower or lower quality:**
  - per-pixel diffuse/specular lighting with normal maps (fits in 1-2 passes; Doom 3-era technique);
  - simple bloom or blur in 8-bit;
  - stencil shadows;
  - shadow maps at low precision;
  - vertex-heavy shaders on the CPU path (fine for low polygon counts).
- **Not workable:**
  - HDR rendering and tone mapping (no float render targets);
  - deferred shading (MRT + float);
  - long fragment shaders (many textures or dozens of ALU ops per pixel: modern post-processing, PBR);
  - vertex texture fetch (terrain displacement);
  - dynamic loops in fragment shaders;
  - anything needing GL 3.x or later.
- **Also limited by speed:** an R250 has ~4 pixel pipelines at ~250 MHz, and multipass multiplies fill cost. Even
  correct output can be too slow for shader-heavy games at high resolutions.

### 8.4 How games reach the OpenGL layer on Windows 98

KernelEx-NG's `OpenGLLayer` hook covers modern (NT-built) programs that load opengl32.dll with LoadLibrary. Most
games instead import OPENGL32 statically, and many are built as Windows 9x programs. Phase 2 therefore also needs a
KernelEx-NG addition: opt-in **per game** (not globally, so native 9x programs keep the system OpenGL), covering static
imports. That is a separate, small KernelEx-NG change, to be designed with the first target game.

### 8.5 Target games

Phase 2 is measured against 2-3 concrete games. Each one gets:
- a GLCAPS-style log of what it asks for;
- which of its shaders translate, emulate or refuse;
- fps and correctness on the Radeon 9000.

First target (2026-12-19): **Minecraft Java 1.16.5**. It mostly uses fixed-function OpenGL and may run on
the R200 driver with little or no translation; Java + LWJGL on Windows 98 is the KernelEx-NG side of it. Newer versions
(1.17+) require an OpenGL 3.2 core context; that is beyond what R200-class hardware can be made to offer and is
only revisited for newer cards. 1-2 more targets to be chosen.

Priority (2026-12-19): the browser/video path (phase 1) comes first; games after it.

## 9. Rules

- Never patch a program or its shipped DLLs. GfxEx is a separate DLL that a program gets only through an opt-in
  setting (KernelEx-NG's `OpenGLLayer`).
- No Microsoft or vendor code in this repository.
- Measure before changing: each assumption above names the probe or source line it comes from.
