# GfxEx

Graphics layers for old graphics cards. They give modern programs the graphics functions they ask for on DirectX 8-class cards (ATI Radeon 8500 / 9000 / 9200) whose drivers
stopped long before those functions existed, by finding out what a program really draws and expressing it in what the card has.

**Works today, on a Mobility Radeon 9000 (32 MB, made in 2002) with Windows 98 SE:**

| Layer | Program | What the graphics card does | Download |
|---|---|---|---|
| [OpenGL](opengl/) | **Chromium 159** | pages, menus, windows, video (YouTube 480p at full speed on a Pentium M with 1.6 GHz) | [opengl-0.1.0](https://github.com/VC-Sandbox/GfxEx/releases/tag/opengl-0.1.0) |
| [Direct3D 9](d3d9/) | **Mypal 78** | pages and video | [d3d9-0.2.0](https://github.com/VC-Sandbox/GfxEx/releases/tag/d3d9-0.2.0) |

Also in the OpenGL layer: a way round an error of ATI's driver that made Minecraft 1.12 unplayable, and framebuffer objects for Minecraft 1.13 and 1.14.

GfxEx is a proof of concept for learning, written with an AI. Only one graphics card has been tested. Save your work before you try it.

**How it works: [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md).** In one sentence: the OpenGL layer runs Chromium's little shader programs on the processor for a few points, sees from the answers which
simple drawing they stand for, and lets the card do that.

## Install

### Chromium (OpenGL layer)

You need Windows 98 SE or ME with [KernelEx-NG](https://github.com/VC-Sandbox/KernelEx-NG) build 223 or later, an ATI card with `GL_ATI_fragment_shader` and its Windows 98 driver, and a Chromium browser that runs on
your processor (current versions need SSE3).

1. Unzip `GfxEx-opengl-0.1.0.zip` into a folder of its own.
2. Run `GFXRUN.EXE` and pick `chrome.exe`. It makes a shortcut with "(GfxEx)" in its name.
3. Close the browser completely and start it with that shortcut.

`GFXRUN.EXE /u` removes the shortcut. Nothing is written into the browser's folder, the Windows folder or the registry.

### Mypal 78 (Direct3D 9 layer)

You need DirectX 9.0c (on Windows 98 / ME the December 2006 redistributable is the last one). The layer works on Windows 98 / ME, 2000, XP and Vista to 11 with 32-bit programs, without KernelEx; Mypal 78 itself needs KernelEx-NG on Windows 98 / ME.

1. Unzip, run `GFXSETUP.EXE` and pick `mypal.exe`. It copies the layer into that folder as `d3d9.dll` and lists the program in `HKLM\Software\GfxEx\D3D9`, value `Programs`.
2. `about:support` in Mypal shows "Direct3D 9" under Compositing.

`GFXSETUP.EXE /u` removes it; `/q` asks nothing (the program must then be given). On any other card, and for programs that are not listed, the layer hands everything on unchanged.

## What it does not do

- It changes no program, no Windows file and no driver.
- It does not make a card faster than it is, and video is still decoded by the processor.
- WebGL, modern games and cards of other makers: not supported. The known limits are listed in [HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md#9-limits).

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

## Documents

- [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md): the whole technique, the errors of ATI's driver, switches, logs, building, testing, source files.
- [opengl/README.md](opengl/README.md) and [d3d9/README.md](d3d9/README.md): what was found and measured, in order.
- [docs/DESIGN.md](docs/DESIGN.md): the plan from before the code, with the measurements behind it.
- [docs/UXP-WGL-COMPOSITOR-CRASH.md](docs/UXP-WGL-COMPOSITOR-CRASH.md): why UXP browsers (Basilisk, Pale Moon) cannot use an OpenGL compositor on Windows today.

## Build

`./build.sh` (MinGW-w64 for i686, Python 3). Output in `build/`. Useful on their own: `GLCAPS.EXE` (what an OpenGL driver offers), `D3D9CAPS.EXE` (what Direct3D 9 offers), `GLBENCH.EXE` (video drawing, card against processor).

Reports from other cards are welcome: please add `GLCAPS.TXT` and the layer's log. The log contains the path of the program, have a look at it first.

## License

Copyright (C) 2026 the GfxEx contributors.

GNU Lesser General Public License, version 2.1; see [LICENSE](LICENSE). Any program may use the GfxEx DLLs, closed ones
too; whoever passes on a changed GfxEx must make the changed source available under the same licence. GfxEx comes without
any warranty. Copies up to the release d3d9-0.1.0 were given out under the MIT License.
