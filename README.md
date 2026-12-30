# GfxEx

**GfxEx lets old graphics cards run programs that ask for a newer Direct3D or OpenGL than the card's driver offers.**

## The problem

A graphics card from around 2002 can still draw quickly. But its driver stopped being updated long ago and only knows the Direct3D and OpenGL of its time. A newer program asks for a later version, gets "not supported",
and then either does not start or draws everything with the processor, which is slow on a computer of that age. Often the card could do the work; it is just asked in a language it does not know.

## What GfxEx does

GfxEx is a translator between the program and the driver:

```
program   ->   GfxEx   ->   the card's own driver   ->   graphics card
"OpenGL 3.2"   translates   "OpenGL 1.3"
```

It tells the program that the newer version is there, takes its drawing commands, and passes them on in a form the old driver understands. What the card has no function for is rebuilt from what it does have, or worked out
by the processor if it is little. The program, the driver and Windows itself are not changed.

It is not an emulator and not a new driver, and it does not make the card faster. It makes the card usable where it would otherwise sit idle.

## The goal

To keep old computers useful: as many newer programs as possible should be drawn by the graphics card that is already in them. The project starts with one family of cards (DirectX 8 class, ATI Radeon 8500 to 9250) and
adds what one program after another needs.

## Where it stands

**This is an early version, not yet a layer for any program you like.** It translates what the programs below use; others will mostly not work yet.

| Part | A program can ask for | The card's driver has | Works with, so far | Download |
|---|---|---|---|---|
| [OpenGL layer](opengl/) | OpenGL 3.2 (the part browsers use) | OpenGL 1.3 | Chromium 159: pages, menus, video | [opengl-0.1.0](https://github.com/VC-Sandbox/GfxEx/releases/tag/opengl-0.1.0) |
| [Direct3D 9 layer](d3d9/) | Direct3D 9 with shader model 2.0 | shader model 1.4 | Mypal 78: pages, video | [d3d9-0.2.0](https://github.com/VC-Sandbox/GfxEx/releases/tag/d3d9-0.2.0) |

The OpenGL layer also translates single functions for programs that mostly use classic OpenGL, such as games: framebuffer objects, `glGenerateMipmap`, textures of any size, small GLSL shaders, and texture
settings that make ATI's driver draw with the processor. Minecraft 1.12 (playable instead of below 1 picture per second) and 1.14 (starts) were tested with it. The list: [docs/HOW-IT-WORKS.md, section 4](docs/HOW-IT-WORKS.md#4-opengl-layer-the-parts).

Tested on one graphics card only, a Mobility Radeon 9000 with 32 MB, under Windows 98 SE. Example: YouTube at 480p plays at full speed in Chromium on a Pentium M with 1.6 GHz.

GfxEx is a proof of concept for learning, written with an AI. Save your work before you try it. How the translation works in detail: [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md).

## Install

### Chromium (OpenGL layer)

You need Windows 98 SE or ME with [KernelEx-NG](https://github.com/VC-Sandbox/KernelEx-NG) build 224 or later, an ATI card with `GL_ATI_fragment_shader` and its Windows 98 driver, and a Chromium browser that runs on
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

## Take part: other graphics cards and hardware welcome

GfxEx was tested on one card only. If you have another one, from any maker, your report helps, even if it says "does not work"; no programming needed. Code for other cards is welcome too. How to report, which hardware would help most,
where a new card touches the code, and how to work on it with an LLM such as Claude or ChatGPT if you like: **[CONTRIBUTING.md](CONTRIBUTING.md)**.

## What it does not do

- It changes no program, no Windows file and no driver.
- It does not make a card faster than it is, and video is still decoded by the processor.
- WebGL, modern games and cards of other makers: not supported. The known limits are listed in [HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md#9-limits).

## What the card saves: an example, measured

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

`./build.sh` (MinGW-w64 for i686, Python 3). Output in `build/`. The test programs are also there ready-made, in [tools/bin](tools/bin/). Useful on their own: `GLCAPS.EXE` (what an OpenGL driver offers), `D3D9CAPS.EXE` (what Direct3D 9 offers), `GLBENCH.EXE` (video drawing, card against processor).

## License

Copyright (C) 2026 the GfxEx contributors.

GNU Lesser General Public License, version 2.1; see [LICENSE](LICENSE). Any program may use the GfxEx DLLs, closed ones
too; whoever passes on a changed GfxEx must make the changed source available under the same licence. GfxEx comes without
any warranty. Copies up to the release d3d9-0.1.0 were given out under the MIT License.
