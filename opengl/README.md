# GfxEx - OpenGL 2.0 layer

An `opengl32.dll` stand-in that offers OpenGL 2.0 (GLSL shaders, framebuffer objects) on drivers that stop at
OpenGL 1.3 with vendor shader extensions (first target: Mobility Radeon 9000, ATI_fragment_shader +
ARB_vertex_program). Plugged in with KernelEx-NG's `OpenGLLayer` setting.

Planned for games (Minecraft 1.16.5 first) after the Direct3D 9 layer; browsers' OpenGL compositors could use it
too (UXP's is blocked by an upstream bug, see [../docs/UXP-WGL-COMPOSITOR-CRASH.md](../docs/UXP-WGL-COMPOSITOR-CRASH.md)).

- GLSL 1.10 -> ARB_vertex_program (or the CPU) and ATI_fragment_shader, multipass where it fits, a clear refusal
  where it does not;
- framebuffer objects over pbuffers, NPOT textures over rectangle textures, float textures packed into 8/16 bit;
- the driver's WGL extension calls crash on a thread that never had a GL context: the layer makes a hidden context
  current first.

Design and limits: [../docs/DESIGN.md](../docs/DESIGN.md) sections 3-8. No code yet.
