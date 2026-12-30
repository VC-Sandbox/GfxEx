# GfxEx

Graphics layers for old graphics cards, on any Windows version from 98 on. They give modern programs the GPU features they ask for
(shader model 2.0 in Direct3D 9, OpenGL 2.0 with GLSL and framebuffer objects) on DirectX 8-class cards whose
drivers stop short of them, by translating to what the card really has. GfxEx was called GL-Ex until 2026-12-19,
when the Direct3D 9 layer joined the OpenGL one.

**Status: the Direct3D 9 layer works (Mypal 78) and the OpenGL layer works (Chromium 159), both on a Mobility Radeon 9000 with Windows 98 SE.**

| Component | For | Status |
|---|---|---|
| [`d3d9/`](d3d9/) - Direct3D 9 layer | browsers: Mypal 78's Direct3D 9 compositor (video and page compositing on the GPU) | works; released |
| [`opengl/`](opengl/) - OpenGL layer | Chromium browsers (OpenGL 3.2 as far as ANGLE uses it); framebuffer objects and GLSL for some games | Chromium works |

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

The Direct3D 9 layer is installed as `d3d9.dll` in the folder of the program that should get it. Windows loads a DLL
from a program's own folder before the system folder, and `d3d9.dll` is not one of the "known DLLs" Windows always
takes from the system folder, so this works the same way on Windows 98 / ME, 2000, XP and Vista to 11, with any GPU
and without KernelEx (32-bit programs, also on 64-bit Windows). The layer loads the real `d3d9.dll` from the system
folder by full path and forwards everything it does not change. It replaces nothing in the system folder and patches
no program; other programs are not affected at all.

What it changes, and only for programs listed in `HKLM\Software\GfxEx\D3D9` `Programs`: on a GPU with pixel
shader 1.4 but not 2.0 (ATI's R200 family: Radeon 8500, 9000, 9100, 9200, 9250 and their Mobility versions) it reports
shader model 2.0 and runs the program's shaders as ps_1_4 versions. On every other GPU - shader model 2.0 and up, or
below 1.4 such as GeForce 3/4 - it passes everything through unchanged, so programs keep their own fallbacks.

Test builds before the first release were loaded through a KernelEx-NG registry value instead
(`HKLM\Software\KernelEx\KexNG` `D3D9Layer`); GFXSETUP removes such an install. The OpenGL layer is still planned
around KernelEx-NG's `OpenGLLayer` value (build 208 and later).

Users switch a program's GPU features on with that program's own settings; GfxEx never changes them.

## Install (Direct3D 9 layer)

1. Install DirectX 9.0c (on Windows 98 / ME the December 2006 redistributable is the last one).
2. Put `gfxd3d9.dll` and `GFXSETUP.EXE` in one folder and run `GFXSETUP.EXE`. Pick the program, for example
   `mypal.exe`. It copies the layer into that program's folder as `d3d9.dll` and lists the exe name in
   `HKLM\Software\GfxEx\D3D9` `Programs`. On Vista and later it asks for administrator rights.
3. In Mypal 78 the Direct3D 9 compositor is on by default; `about:support` shows "Direct3D 9" under Compositing.

Command line: `GFXSETUP.EXE [program.exe]` installs, `GFXSETUP.EXE /u [program.exe]` removes, `/q` asks nothing (the
program must then be given). Setup refuses a folder whose `d3d9.dll` is not the GfxEx layer. The layer needs no D3DX:
its ps_1_4 shaders are assembled at build time. Without setup: copy `gfxd3d9.dll` to the program's folder, rename it
`d3d9.dll` and add the exe name to `Programs`.

## Requirements

- Direct3D 9 layer: DirectX 9.0c. Windows 98 / ME, 2000, XP or later; 32-bit programs. Mypal 78 itself needs
  KernelEx-NG on Windows 98 / ME (the layer does not). The shader translations cover Mypal 78's compositor.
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

Copyright (C) 2026 the GfxEx contributors.

GNU Lesser General Public License, version 2.1; see [LICENSE](LICENSE). Any program may use the GfxEx DLLs, closed ones
too; whoever passes on a changed GfxEx must make the changed source available under the same licence. GfxEx comes without
any warranty. Copies up to the release d3d9-0.1.0 were given out under the MIT License.
