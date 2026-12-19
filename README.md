# GL-Ex

An OpenGL layer for old graphics cards. It offers the OpenGL 2.0 features modern programs require (GLSL shaders,
framebuffer objects) on top of drivers that stop at OpenGL 1.3/1.4, by translating them to what the card's driver
really has.

**Status: design and measurements only. No layer code yet.** The first step is a prototype "gate" for a browser's
OpenGL compositor; OpenGL 2.0 games follow as a later phase (see Plan).

## Why

Windows 98-era drivers for DirectX 8-class cards (ATI Radeon 8500/9000/9200 "R200/R250", later also NVIDIA
GeForce 3/4) expose OpenGL 1.3 with vendor shader extensions, but no GLSL and no framebuffer objects. Modern
browsers' GPU paths need both. On Windows 98 with [KernelEx-NG](https://github.com/VC-Sandbox/KernelEx-NG),
Basilisk (UXP) composites everything on the CPU. On a Pentium M 1.6 GHz test machine, software 2D drawing (pixman:
blits, OVER compositing, scaling) took at least 14.6% of Basilisk's CPU time during YouTube playback.

Measured on a Mobility Radeon 9000 (Windows 98 SE, Catalyst 2004, GL 1.3.4067). Each frame: upload YV12,
convert to RGB, scale and present.

| Video -> window | GPU (GL 1.3 + ATI_fragment_shader) | Software (C convert + bilinear + blit) |
|---|---|---|
| 640x360 -> 854x480 | 2.8-3.3 ms/frame | 20.1 ms/frame |
| 854x480 -> 854x480 | 2.6 ms | 23.7 ms |
| 1280x720 -> 1280x720 | 6.7 ms | 57.7 ms (15 fps max) |
| 640x360 -> 1400x788 | 1.1 ms | 47.1 ms (20 fps max) |

Details, caveats and the full analysis: [docs/DESIGN.md](docs/DESIGN.md).

## How it plugs in

GL-Ex is a DLL with its own module name (not `opengl32.dll`). It loads the system `OPENGL32.DLL` itself, by full
path, and forwards everything it does not change. It replaces nothing in the system folder and patches no program.

- **Windows 98 + KernelEx-NG** (build after 207): set `HKLM\Software\KernelEx\KexNG` `OpenGLLayer` = the full path of
  the GL-Ex DLL. Modern (NT-built) programs that load `opengl32.dll` by name then get GL-Ex. Windows 98 programs,
  programs that ship their own `opengl32.dll`, and everything while the value is absent keep the system OpenGL.
- Windows 2000/XP with the same cards could use it too. That needs its own loading method, not designed yet.

The user switches a browser's OpenGL compositor on with the browser's own settings. GL-Ex never changes them.

## Plan

1. **Gate prototype (1-2 weeks):** just enough GL 2.0 for Basilisk's OpenGL compositor (CompositorOGL) to start on a
   Radeon 9000:
   - shader/program objects, uniforms and generic vertex attributes;
   - a small GLSL-subset translator to ARB_vertex_program + ATI_fragment_shader for the compositor's shader variants;
   - framebuffer objects emulated with pbuffers.

   Pass: the compositor starts, pages and video draw correctly, and a 30-minute YouTube session is stable. Then
   profile it. If it fails on the browser side, stop there.
2. Only after the gate passes: a complete GLSL-subset compiler, robustness, and a setup that writes the
   `OpenGLLayer` value.
3. **OpenGL 2.0 compatibility for games:**
   - translate GLSL 1.10 shader by shader: vertex shaders to ARB_vertex_program or the CPU; fragment shaders to
     ATI_fragment_shader, with multipass where they fit and a clear refusal where they do not;
   - emulate what can be emulated: FBOs over pbuffers, NPOT over rectangle textures, float textures packed into
     8/16 bit.

   What R200-class cards can and cannot run (no float render targets, short fragment shaders, low precision) is in
   [docs/DESIGN.md section 8](docs/DESIGN.md). Measured against 2-3 games chosen by the user. Loading the layer into
   games needs a per-game KernelEx-NG option (static imports, Windows 9x-built games).
4. Other card families (GeForce 3/4: NV_register_combiners/texture_shader).

## Tools

- `tools/glcaps.c`: what the OpenGL ICD (version, extensions, entry points, pixel formats) and Direct3D 9 report.
  Writes `GLCAPS.TXT` next to the exe.
- `tools/glbench.c`: the GPU-vs-software video compositing benchmark above.
  `GLBENCH.EXE <W> <H> <OW> <OH> <fps> <secs>` appends to `GLBENCH.TXT`.

Build (MinGW-w64, i686): `./build.sh`.

## License

MIT, see [LICENSE](LICENSE).
