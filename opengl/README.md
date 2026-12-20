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
