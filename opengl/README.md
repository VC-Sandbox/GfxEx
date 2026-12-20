# GfxEx - OpenGL 2.0 layer

An `opengl32.dll` stand-in that offers OpenGL 2.0 (GLSL shaders, framebuffer objects) on drivers that stop at
OpenGL 1.3 with vendor shader extensions (first target: Mobility Radeon 9000, ATI_fragment_shader +
ARB_vertex_program). Like the Direct3D 9 layer it is installed as `opengl32.dll` in the program's own folder (for Java
programs, the folder of the `javaw.exe` that runs them), so it needs no KernelEx hook.

Planned for games (Minecraft 1.16.5 first) after the Direct3D 9 layer; browsers' OpenGL compositors could use it
too (UXP's is blocked by an upstream bug, see [../docs/UXP-WGL-COMPOSITOR-CRASH.md](../docs/UXP-WGL-COMPOSITOR-CRASH.md)).

- GLSL 1.10 -> ARB_vertex_program (or the CPU) and ATI_fragment_shader, multipass where it fits, a clear refusal
  where it does not;
- framebuffer objects over pbuffers, NPOT textures over rectangle textures, float textures packed into 8/16 bit;
- the driver's WGL extension calls crash on a thread that never had a GL context: the layer makes a hidden context
  current first.

Design and limits: [../docs/DESIGN.md](../docs/DESIGN.md) sections 3-8.

**Stage 1 (observe), 2026-12-20:** `gfxogl.dll` forwards all 368 exports of Windows 98's `opengl32.dll` through jump
thunks (`gen_oglfwd.py` -> `ogl_thunks.S`; resolved on first call, so no argument counts are needed) and logs to
`GFXEX_OGL.LOG`: pixel formats, contexts, each `glGetString` answer and every function looked up with
`wglGetProcAddress`, marked `yes` or `MISSING` in the driver. Test PC (Windows 98 SE, ATI driver 1.3.4067):
GLCAPS through the layer sees the driver unchanged; GLBENCH GPU path 2.55 ms/frame at 854x480 (2.6 ms without the
layer). Wine: the same.

## What Minecraft Java 1.16.5 needs (public sources, checked 2026-12-20; no game code used)

- **OpenGL 2.0.** Required since 1.15 (snapshot 19w34a); 1.17 moved to 3.2 core, so 1.16.5 is the last version
  within reach. GLFW 3.3 (in LWJGL 3.2.2, which 1.16.5 uses on Windows with Java 8) parses `GL_VERSION` after making
  the context and fails with "Requested OpenGL version 2.0, got version 1.3" below that, also on the plain
  `wglCreateContext` path. So the layer must report a `GL_VERSION` of 2.0 that `sscanf("%d.%d")` reads, and must not
  advertise `WGL_ARB_create_context` unless it implements it.
- **Vertex buffer objects** always (the option to turn them off went in 18w44a); the driver has ARB_vertex_buffer_object,
  so the core 1.5 names map onto it.
- **Framebuffer objects.** 1.14 on a GL 1.4 driver stops with "The driver does not appear to support framebuffer
  objects" (MC-164136); the FBO switch also went in 18w44a. The R250 driver has none: emulate over pbuffers /
  render-to-texture.
- **GLSL 1.10** for the post effects (entity outline / glowing, spectator mob views); "Fabulous" graphics needs more
  (several render targets with depth) and comes last. Fast/Fancy world drawing is fixed-function.
- **Loading:** GLFW loads `opengl32.dll` by bare name (`LoadLibraryA`), LWJGL as library "opengl32" (its own search
  path, then the system search, then `java.library.path`). So `opengl32.dll` beside `javaw.exe` is found unless a
  launcher points `org.lwjgl.librarypath` at a folder with another copy.
- LWJGL 3.2.2's natives are subsystem 6.0 DLLs importing post-98 APIs: KernelEx-NG runs them on Windows 98.
- Mesa (llvmpipe) is no fallback on this machine: the Windows 98 builds need SSE3 (Pentium M has SSE2).
