# GfxEx

Graphics layers for old graphics cards on Windows 98. They give modern programs the GPU features they ask for
(shader model 2.0 in Direct3D 9, OpenGL 2.0 with GLSL and framebuffer objects) on DirectX 8-class cards whose
drivers stop short of them, by translating to what the card really has. GfxEx was called GL-Ex until 2026-12-19,
when the Direct3D 9 layer joined the OpenGL one.

**Status: the Direct3D 9 layer works (Mypal 78 on a Mobility Radeon 9000, Windows 98 SE). The OpenGL layer is a design.**

| Component | For | Status |
|---|---|---|
| [`d3d9/`](d3d9/) - Direct3D 9 layer | browsers: Mypal 78's Direct3D 9 compositor (video and page compositing on the GPU) | works; first release |
| [`opengl/`](opengl/) - OpenGL 2.0 layer | games (Minecraft 1.16.5 first), later browsers' OpenGL compositors | second |

## Why

Windows 98-era drivers for DirectX 8-class cards (ATI Radeon 8500/9000/9200 "R200/R250", later also NVIDIA
GeForce 3/4) offer Direct3D shader model 1.x and OpenGL 1.3 with vendor shader extensions. Modern programs want
shader model 2.0 or GLSL, so they fall back to the CPU. On a Pentium M 1.6 GHz test machine (Mobility Radeon 9000,
Windows 98 SE + [KernelEx-NG](https://github.com/VC-Sandbox/KernelEx-NG)) playing 480p H.264 in Mypal 78, the
browser's compositor took more CPU than decoding the video:
- Skia's bilinear scaling of each frame to its on-screen size: about 40% of the main process;
- Windows 98's 16-bit GDI blit to the screen: about 16%;
- YUV to RGB conversion: about 5%.

The GPU does all three almost for free. Measured with plain GL 1.3 + ATI_fragment_shader (each frame: upload YV12,
convert to RGB, scale and present):

| Video -> window | GPU | Software (C convert + bilinear + blit) |
|---|---|---|
| 640x360 -> 854x480 | 2.8-3.3 ms/frame | 20.1 ms/frame |
| 854x480 -> 854x480 | 2.6 ms | 23.7 ms |
| 1280x720 -> 1280x720 | 6.7 ms | 57.7 ms (15 fps max) |
| 640x360 -> 1400x788 | 1.1 ms | 47.1 ms (20 fps max) |

Video decoding stays on the CPU: these cards have no H.264/VP9 decoder.

## Why Direct3D 9 first

Mypal 78 tries its Direct3D 9 compositor by default. On the Radeon 9000 with DirectX 9.0c installed it fails at one
check only, "[D3D9] insufficient capabilities": it needs vertex and pixel shader 2.0, the card has 1.1 and 1.4. Every
other capability it tests is there (decoded check and measured caps: [docs/DESIGN.md section 2a](docs/DESIGN.md)).
The Direct3D 9 layer reports shader 2.0, runs vertex shaders in DirectX's software vertex processing, and translates
Mypal's fixed set of precompiled ps_2_0 pixel shaders to ps_1_4. That is much smaller than OpenGL 2.0 (no GLSL
compiler, no framebuffer emulation: Direct3D render targets work on this card).

## How it plugs in

Each layer is a DLL with its own module name. It loads the system DLL (`d3d9.dll` / `opengl32.dll`) itself, by full
path, and forwards everything it does not change. It replaces nothing in the system folder and patches no program.
On Windows 98 + KernelEx-NG a registry value names the layer; modern (NT-built) programs that load the system DLL by
name then get the layer, Windows 98 programs and programs that ship their own copy do not:
- OpenGL: `HKLM\Software\KernelEx\KexNG` `OpenGLLayer` = full path (KernelEx-NG build 208 and later);
- Direct3D 9: `HKLM\Software\KernelEx\KexNG` `D3D9Layer` = full path (the first KernelEx-NG release after build 209).

Users switch a program's GPU features on with that program's own settings; GfxEx never changes them.

## Install (Direct3D 9 layer, Windows 98 / ME)

1. Install DirectX 9.0c and a KernelEx-NG build that has the `D3D9Layer` setting.
2. Put `gfxd3d9.dll` and `GFXSETUP.EXE` in one folder and run `GFXSETUP.EXE`. It copies the layer to
   `Program Files\GfxEx`, sets `D3D9Layer`, and lists `mypal.exe` in `HKLM\Software\GfxEx\D3D9` `Programs`.
3. In Mypal 78 the Direct3D 9 compositor is on by default; `about:support` shows "Direct3D 9" under Compositing.

`GFXSETUP.EXE /u` removes it (`/q`: no questions). The layer changes nothing for programs that are not listed, and
nothing for Windows 98 programs. It needs no D3DX: its ps_1_4 shaders are assembled at build time.

## Requirements

- Direct3D 9 layer: DirectX 9.0c on Windows 98 (the December 2006 redistributable is the last one for Windows 98;
  it installs completely under KernelEx-NG build 209 and later).
- OpenGL layer: the card's own OpenGL driver (ICD).

## Tools

- `tools/glcaps.c`: what the OpenGL ICD (version, extensions, entry points, pixel formats) reports. Writes
  `GLCAPS.TXT` next to the exe.
- `tools/d3d9caps.c`: Direct3D 9 load, adapter caps (shader versions, texture limits, caps bits), device and
  render-target creation. `D3D9CAPS.EXE [out]` appends to `d3d9caps.txt`.
- `tools/glbench.c`: the GPU-vs-software video compositing benchmark above.
  `GLBENCH.EXE <W> <H> <OW> <OH> <fps> <secs>` appends to `GLBENCH.TXT`.

Build (MinGW-w64, i686): `./build.sh`.

## Documents

- [docs/DESIGN.md](docs/DESIGN.md): measurements, the driver's limits, both layers' designs, risks, the games phase.
- [docs/UXP-WGL-COMPOSITOR-CRASH.md](docs/UXP-WGL-COMPOSITOR-CRASH.md): why UXP browsers (Basilisk, Pale Moon) cannot
  use an OpenGL compositor on Windows today.

## License

MIT, see [LICENSE](LICENSE).
