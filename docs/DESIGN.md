# GL-Ex design notes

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

## 2. Why not Direct3D 9 / ANGLE

- UXP has no Direct3D 9 compositor. Compositing on Windows is D3D11, OpenGL through WGL (desktop GL, not ANGLE), or
  Basic (CPU). ANGLE is used only for WebGL, which normal YouTube playback does not use.
- The ANGLE bundled with Basilisk (2.1.0) requires pixel shader 3.0 (`cmp PixelShaderVersion, 0xFFFF0300`), not 2.0.
  A D3D9 layer would have to turn ps_3_0 into ps_1_4: 16 samplers -> 6, 224 constants -> 8, loops, IEEE floats.
- Result: no gain for YouTube from a D3D9 layer. OpenGL is the route that reaches the compositor.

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

1. Gecko's Windows OpenGL compositor is unsupported upstream. It may have bugs of its own on 98.
2. A 2004 Windows 98 ICD under a browser's load (many textures, several contexts, pbuffers) may be unstable.
3. Colour matrix, blur and advanced blend modes cannot fit ps_1_4. They must fail cleanly.
4. VRAM is 32-64 MB. A full-window layer at 1400x1050 is about 6 MB.

## 8. Rules

- Never patch a program or its shipped DLLs. GL-Ex is a separate DLL that a program gets only through an opt-in
  setting (KernelEx-NG's `OpenGLLayer`).
- No Microsoft or vendor code in this repository.
- Measure before changing: each assumption above names the probe or source line it comes from.
