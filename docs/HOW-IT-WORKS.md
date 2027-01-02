# How GfxEx works

GfxEx lets old graphics cards run programs that ask for a newer Direct3D or OpenGL than the card's driver offers; today that means cards of the DirectX 8 class and programs that
want Direct3D shader model 2.0 or OpenGL 2.0 to 3.2. The cards are not made to do something they cannot: GfxEx finds out what a program really draws and expresses it in what the card has. This file explains how. Measurements and
the history of each decision are in [../d3d9/README.md](../d3d9/README.md), [../opengl/README.md](../opengl/README.md) and [DESIGN.md](DESIGN.md).

Contents: [1 Overview](#1-overview) · [2 Getting into a program](#2-getting-into-a-program) · [3 Direct3D 9 layer](#3-direct3d-9-layer) ·
[4 OpenGL layer: the parts, and what they translate for games](#4-opengl-layer-the-parts) · [5 OpenGL 3.2 for Chromium](#5-opengl-32-for-chromium) ·
[6 Windows, menus, full screen](#6-windows-menus-full-screen) · [7 What the layer tells KernelEx-NG and the other way round](#7-the-host-interface) ·
[8 Errors of ATI's Windows 98 driver](#8-errors-of-atis-windows-98-driver) · [9 Limits](#9-limits) · [10 Switches and logs](#10-switches-and-logs) ·
[11 Building and testing](#11-building-and-testing) · [12 Source files](#12-source-files)

## 1 Overview

There are two DLLs. Each stands between one program and the system's own graphics DLL.

```
 Mypal 78                          Chromium
    | Direct3D 9                      | OpenGL 3.2 (through ANGLE)
 gfxd3d9.dll  (as d3d9.dll)        gfxogl.dll
    | shader model 1.1 / 1.4          | OpenGL 1.3 + ATI_fragment_shader
 system d3d9.dll                   system opengl32.dll
    |                                 |
 the card's driver  ------------------+
```

| | Direct3D 9 layer | OpenGL layer |
|---|---|---|
| Program | Mypal 78 (Gecko's compositor) | Chromium 159; parts for LWJGL 3 and cocos2d-x games |
| What is missing | pixel and vertex shader 2.0 | everything above OpenGL 1.3: GLSL, framebuffer objects, texture sizes that are no power of two |
| Way | a fixed set of 12 pixel shaders, each translated by hand to ps_1_4 | shaders are not translated but **evaluated**, the result is drawn with fixed functions |
| Tested on | Mobility Radeon 9000, Windows 98 SE | the same |

Three rules hold for both:

- **No program is changed.** No file of it is patched or replaced, no code of it rewritten.
- **Nothing in the system is replaced.** The real DLL is loaded from the system folder by its full path.
- **Only where it helps.** On a card or in a program that does not need it, every call is handed on unchanged.

## 2 Getting into a program

**Direct3D 9:** the layer lies in the program's own folder as `d3d9.dll`. Windows looks there first, and `d3d9.dll` is not one of the DLLs it always takes from the system
folder. That works from Windows 98 to 11 and needs nothing else. `GFXSETUP.EXE` copies it there and lists the program in `HKLM\Software\GfxEx\D3D9`, value `Programs`.
A program that is not listed gets pure forwarding.

**OpenGL, games:** the same way, as `opengl32.dll` in the folder of the program (for Java programs the folder of `javaw.exe`).

**OpenGL, Chromium:** Chromium loads `opengl32.dll` from the system folder on purpose, so a copy beside it is not looked at. On Windows 98, KernelEx-NG does the loading for modern
programs. When the environment variable `KEXNG_OPENGLLAYER` holds the path of a DLL, it loads that one instead, for this program only. `GFXRUN.EXE` sets the variable, adds Chromium's
own switches for drawing with OpenGL and starts the browser. (The registry value `HKLM\Software\KernelEx\KexNG`, `OpenGLLayer`, does the same for all modern programs.)

**Forwarding.** All 368 exports of Windows 98's `opengl32.dll` are jump thunks (`gen_oglfwd.py` writes `ogl_thunks.S`). A thunk jumps to the real function with the stack untouched, so the number
of its arguments does not matter; the address is looked up at the first call. Functions the layer has something to do with are ordinary C functions instead.

## 3 Direct3D 9 layer

Gecko's Direct3D 9 compositor checks the card's abilities and gives up at one point: it wants vertex and pixel shader 2.0. The layer

1. **says yes** to that question, for the listed program on hardware with pixel shader 1.4;
2. creates the device with **software vertex processing**. DirectX itself then runs vs_2_0 on the processor: a few rectangles per picture;
3. recognises each **pixel shader** by a checksum of its bytecode and gives the card a version for ps_1_4 (`gecko_ps14.h`). Gecko ships 12, always the same.

ps_1_4 has 6 textures, two phases of 8 instructions, and constants from -1 to 1. YCbCr to RGB needs factors up to 2, so the constants are divided by 4 and the results multiplied by 4 (`_x4`).
The translations are assembled at build time by `gen_ps14.py`, so no part of the DirectX SDK is needed at run time.

Everything else in this layer goes round errors of the driver: it mixes up the sizes of textures on different stages, leaves an old coordinate scale behind, and so on.
[../d3d9/README.md](../d3d9/README.md) describes each with its test program.

## 4 OpenGL layer: the parts

The layer is one DLL with parts that switch themselves on, each only for the programs that need it.

| File | For | On when |
|---|---|---|
| `gfxogl.c` | everyone: forwarding, log, texture LOD workaround | always; the workaround only on ATI's Windows 9x driver |
| `ogl_fbo.c` | framebuffer objects, any texture size (Minecraft 1.13 / 1.14) | LWJGL 3 or cocos2d-x is loaded and the driver has no framebuffer objects |
| `ogl_glsl.c` | OpenGL 2.0 for cocos2d-x 2.x games: eight known tiny shaders become fixed functions | `libcocos2d.dll` is loaded and the driver has no GLSL |
| `ogl_gl32.c` | OpenGL 3.2 as ANGLE uses it: Chromium | ANGLE is in the process (`chrome.dll`, `msedge.dll`, `libGLESv2.dll`, `libcef.dll`) and the driver has no GLSL |

Sections 5 and 6 are about the last one. The rest of this section is about the first three: what they translate for programs that mostly use classic OpenGL (fixed functions, vertex arrays, display lists) and need
a few newer things on top, as many games do.

### 4.1 What is translated

| The program uses | This driver | What the layer makes of it |
|---|---|---|
| Framebuffer objects (`glGenFramebuffers`, ... with and without `EXT`) | none | drawn in the window's back buffer and copied into the texture on the card, or not copied at all: [4.2](#42-framebuffer-objects) |
| Renderbuffers for depth and stencil | none | the window's own depth and stencil buffer serves |
| `glGenerateMipmap` | only automatic mipmaps when level 0 is written (`SGIS_generate_mipmap`) | automatic mipmaps are switched on, level 0 is read and written once more, and they are switched off again |
| Textures of any size | power-of-two sizes only | the next larger size, with scaled coordinates: [4.3](#43-textures-of-any-size) |
| Many small updates of a texture as RGBA bytes (animated textures) | takes them, but it is not the card's own order | reordered to BGRA (`8_8_8_8_REV`) before they are handed over, up to 64x64 pixels |
| `GL_TEXTURE_MIN_LOD`, `GL_TEXTURE_MAX_LOD` | takes them, then draws **everything** with the processor (a clear: 550 ms instead of 1.5) | `MAX_LOD` becomes `GL_TEXTURE_MAX_LEVEL`, which limits the mipmaps in the same way without that effect; `MIN_LOD` is left out |
| Small GLSL programs (OpenGL 2.0) | no GLSL | recognised by their text, drawn with fixed functions: [4.4](#44-small-glsl-programs) |

### 4.2 Framebuffer objects

A program draws into a framebuffer object to get a picture as a texture. Here it draws into the back buffer instead, without knowing:

- **Leaving the framebuffer:** the drawn part is copied into its texture (`glCopyTexSubImage2D`, on the card).
- **Coming back to it:** if the program clears everything first, nothing has to be done. If not, the texture is drawn into the back buffer again, so the program finds the picture it left.
- **The window's own picture** is kept in the same way, but only for programs that draw to the window, then to a framebuffer, then to the window again.
- **Reading** (`glReadPixels`, `glCopyTexImage2D`, `glGetTexImage`, screenshots) first makes sure that the right picture is there.
- **Attaching a texture that has contents** keeps them.

**The direct way.** Many games draw the whole picture into one framebuffer as large as the window, and then put its texture over the window. That would be a copy of the whole window for each picture, for nothing: the picture is in the back
buffer already. The layer recognises this last step: one rectangle, exactly over the whole window, plain white, no blending, nothing else switched on, and texture and window agree at every corner. It leaves it out and copies nothing. As soon as the
program does anything else with the texture or the window, the copy is made after all.

This works only if the back buffer still has its picture after `SwapBuffers`, which OpenGL does not promise. So the layer measures it at the start: eight pixels before and after. Until three pictures in a row were right it makes the
copies as well, and with a driver that does not keep the picture it stays with them.

### 4.3 Textures of any size

The texture is made in the next power-of-two size and the picture put in its corner. Then

- the coordinates are scaled with the texture matrix, multiplied with the program's own matrix, around each draw that uses such a texture (on two texture units);
- the last row and column are repeated once in the free part, or smoothing would mix in what lies there and darken the edge;
- questions for the size, and reading the texture back, give the size the program knows. (Without that, a program that reads its texture gets more than its memory can hold and crashes.)

Such a texture cannot be repeated (`GL_REPEAT`) and has no mipmaps.

### 4.4 Small GLSL programs

2D engines of the OpenGL 2.0 time draw everything with a handful of tiny shaders, each of which is just what OpenGL 1.x does without shaders. The source text is brought into a plain form (no comments, no spaces, `#ifdef GL_ES` worked out) and compared
with known patterns; the names in it may be any.

| The fragment shader computes | Drawn with |
|---|---|
| a colour | the vertex colour |
| a texel | the texture |
| colour x texel | texture environment `MODULATE` |
| the same, but nothing where the texel's alpha is below a limit (`discard`) | alpha test. It sees the product with the vertex alpha, so the limit is scaled by that; where alpha is not used otherwise, the texture's alone goes to the test |
| the colour, with alpha x the texel's alpha (text) | the texture as an alpha mask |
| a round dot (`step(length(...))`) | a 128x128 texture with a circle |

The vertex shader's matrix (one, or projection x model) becomes the projection matrix, its attributes become the vertex, colour and texture coordinate arrays, a colour uniform becomes the current colour, and the point size is passed on. An unknown
fragment shader is drawn as colour x texture and logged with its text. The other functions of OpenGL 2.0 exist, because loaders look for all of them, but do nothing.

### 4.5 Contexts and loading

- Everything the layer remembers is kept **per context**, and names (textures, framebuffers, shaders) per group of contexts that share them, as OpenGL does. Games make a new context when they change to full screen.
- Some programs load `opengl32.dll` twice, once for their window and once for drawing. Windows 98 then answers with the one of two DLLs of that name that finished loading last, which was the real one. The layer therefore loads the real one while it is being
  loaded itself.
- If a program's clears take more than 100 ms three times in a row, the layer changes one setting after another, measures each, and writes the times into the log. That helps to find
  errors like the one with the LOD limits.

### 4.6 Limits of these parts

- A framebuffer cannot be larger than the window. It has one colour texture. Depth is lost when the program changes between framebuffers.
- Framebuffer objects are offered only to programs that are known to stop without them (LWJGL 3, cocos2d-x), because some programs are faster without. `GFXEX_FBO=1` offers them to any program.
- The PC used for testing stopped several times while a game drew through framebuffer objects. With the direct way, the reordered texture updates and the slowest AGP setting in the driver, later runs of up to 30 minutes went through. Which of these matters
  is not known, and the cause is not proven.
- The GLSL part passed its tests on the card, but has not been tried with a game there.

## 5 OpenGL 3.2 for Chromium

### 5.1 Why a claim of 3.2 is enough

Chromium draws with OpenGL ES 2.0. ANGLE, which is built into it, turns that into the system's OpenGL and refuses anything below version 3.2. But with a compatibility context that lacks some
extensions ANGLE offers its program only ES 2.0, and then uses about 80 functions. With `--disable-gpu-rasterization` the processor paints the page contents into tiles, and the graphics card
only puts them together: some 40 draw calls per picture with short shaders. The layer therefore says "3.2.0" and implements those functions. It is not a general OpenGL 3.2.

### 5.2 Vertices

Buffers stay in system memory. A vertex shader is parsed when it is compiled (`ogl_gl32.c` has a small GLSL parser that builds a tree) and **run on the processor** for each corner. A picture has
a few hundred corners, so that costs little. The result, a position from -1 to 1, goes to the card as it is.

### 5.3 Fragment shaders are asked, not translated

A shader of this card has 16 instructions; Skia's shaders do not fit, and a translator would be large. But almost every one of them computes something simple: **colour = texel x factor**. The layer
finds that out by running the shader itself, on the processor, a few times per figure:

1. With **white texels**, at each corner. The result is the factor, and the coordinate with which the shader looked into its texture is that corner's texture coordinate.
2. With **black, transparent texels**. If something opaque still comes out, the shader ignores the texture's alpha; if colour comes out, it adds something (logged).

The card then draws one textured rectangle with a colour per corner, which it has been able to do since OpenGL 1.0. The evaluator knows the part of GLSL that ANGLE writes. What it does not know is logged with its
text and drawn as texture x colour.

**Three cases need more:**

| Case | How it is noticed | What is done |
|---|---|---|
| **Video**: three planes Y, U, V | three textures | The shader is run with the planes at 0.5, then with one plane at a time at 0.6. The differences are the colour matrix, whatever kind of video it is. One ATI_fragment_shader applies it on the card. |
| **Shapes**: round corners, circles, soft edges | the shader uses the pixel's place (`gl_FragCoord`, `fwidth`, ...) or a coverage value | The shader is run for the pixels of the figure that are neither wholly inside nor outside, and the coverage becomes a **mask texture** on a second texture unit. |
| **Gradients** with several colour stops | the colour does not run evenly between the corners | The shader is run at about 2000 places; the result is a small texture that the card smooths. Skia's dither noise is held at its middle value, which adds nothing. |

Masks and gradients are kept (32 of them) under a checksum of the shader, its constants and the figure. Drawing the same button again costs nothing.

**Kept results.** In a browser nearly every picture consists of the same steps as the one before. So the results of a shader for a figure are kept and used again as long as nothing that goes into them has changed (`GFXEX_MEMO`).
What has to be calculated runs as machine code for the floating-point unit, made from the shader when it is first used (`ogl_jit.c`, `GFXEX_JIT`). Together this took the time for shaders in a scrolling page from about 4 ms to
0.2 ms a picture. Both have a mode that checks every result against the plain way.

### 5.4 Textures

The driver takes only power-of-two sizes. Each texture gets the next larger size, the coordinates are scaled, and the last row and column are repeated once so that smoothing at the edge has something right to read.
Formats with one or two channels, which ANGLE asks for as red and red-green, become luminance and luminance-alpha.

### 5.5 Framebuffer objects

The driver has none. A framebuffer is drawn in the lower left corner of the window's **back buffer**, which nobody sees, and copied into its texture on the card when the program leaves it. What was in that corner
is put aside in a texture before and put back after, if the window's own picture had already begun.

- **Too large:** a framebuffer larger than the window, or a second large one in the same picture, is drawn at 1/2 or 1/4 of its size.
- **The whole page:** some effects (a blur behind something) make Chromium draw the complete page into a framebuffer first. Copying 1400x1050 pixels to and fro would take too long. The layer notes where that
  texture ends up in the window; from the next picture on it draws the framebuffer straight to that place, upside down as it will be shown, and leaves out the drawing of the texture.
- **Kept pictures:** a small one is read back and handed to the driver as an ordinary texture, because the driver loses parts of copied ones ([section 8](#8-errors-of-atis-windows-98-driver)).

**The hang, and the way round it.** ATI's Windows 98 driver does not copy a picture from the back buffer straight into a texture: the chip first draws it into a buffer in main memory, a new one each time. In all 13 hangs that were
recorded, the chip had stopped for good in that step, and Windows with it. Waiting for the chip before and after each copy (`cardcopy()`, `GFXEX_FBCOPY=2`) ended it: 9 hangs in about 25 page loads before, none in the 14 loads of the comparison
(8 this way, 6 with pictures read back instead) and none in any test since. Why the chip stops is not proven; a likely reason is that the driver gives the buffer back too early. A framebuffer that has been drawn with exactly the same steps as the last time is not copied again at all.

### 5.6 A film in the window: one picture

1. Chromium's video thread decodes a frame on the processor and hands over three planes: upload of about 350 KB at 360p.
2. The vertex shader is run for the page tiles, the video and the toolbar: some 40 figures.
3. The page tiles are drawn as textured rectangles. The video is drawn with the ATI_fragment_shader: matrix, scaling and, with round corners, the mask, all in one pass on the card.
4. The window is shown.

## 6 Windows, menus, full screen

Most of the work in the browser part is not about drawing but about windows, because of ATI's driver ([section 8](#8-errors-of-atis-windows-98-driver)).

**One drawing area.** The driver hangs when a window it draws in changes its size, and a 32 MB card cannot hold the buffers of two large windows. So all browser windows share **one** child window, as large as the screen,
with one context. It is never resized, only moved, so that its lower edge lies at the window's lower edge; the window cuts off the rest. It is disabled, so the mouse goes to the browser. A thread of its own answers its messages.

**Who has it.** The window in front. When another one comes to the front:

1. it is not ready for the area yet, so its first picture is drawn in the area's back buffer, read back and put on the screen with GDI;
2. the area is *asked* to come (a posted message; nobody waits, because `SetParent` waits for the threads of both windows and one of them may be waiting for the drawing);
3. every picture begins with a look at where the area is. As soon as it has arrived, pictures are drawn and shown directly.

Windows further back stay with way 1. They seldom change; a film there runs at 5 to 7 pictures per second. A hook tells the layer when a window is about to be destroyed; the area then moves to a hidden window first.

**Menus and bubbles** are windows too, and the driver has room for ten in a process. It never gets to know them: they are drawn in the small window that ANGLE keeps hidden, read back and shown with GDI (about 8 ms).

**Only what has changed.** While something covers the window, the driver copies the whole picture once per visible rectangle: 61 ms under a menu with round corners. The layer notes each drawing step with a checksum, compares it with the
picture before and tells the driver which rectangle differs (`GL_WIN_swap_hint`).

**Full card.** If the card is full when the area moves, the driver draws with the processor from then on. The layer notices the slow calls, gives its masks away and has the area placed again.

## 7 The host interface

Anything that loads the OpenGL layer can use these; KernelEx-NG does.

| Direction | Name | Meaning |
|---|---|---|
| host -> layer | environment `KEXNG_GLSHOW=1`, set before the layer is loaded | "I will call `GfxExShowing` and `GfxExShow`" (KernelEx-NG build 224 and later) |
| host -> layer | `void WINAPI GfxExShowing(HDC)` | the program is about to call `SwapBuffers`; an unfinished framebuffer is completed |
| host -> layer | `BOOL WINAPI GfxExShow(HDC)` | instead of `SwapBuffers`. TRUE: the picture is on the screen, do not call `SwapBuffers`. ANGLE calls GDI's `SwapBuffers`, which goes past an `opengl32.dll`; that is why the host has to help |
| host -> layer | `void WINAPI GfxExEnding(void)` | the process is about to end with `TerminateProcess`; the video memory is given back now, because Windows 98 runs no `DllMain` then |

## 8 Errors of ATI's Windows 98 driver

Driver 1.3.4067 for the Radeon 9000. Each has a test program that shows it **without** GfxEx.

| Error | Test | Way round it |
|---|---|---|
| Hangs for ever, waiting for a command buffer, when a window grows while pictures are copied out of it (after 3 to 9 changes) | `glresize.c` | the drawing area that keeps its size |
| A texture filled by a copy loses bricks of 64 texels when the driver moves it: a third at 1024 bytes per row, all at 4096 | `glback.c`, `glback2.c` | small ones are read back and handed over |
| Room for ten windows in a process; then drawing by the processor, wrong pictures, a crash | `glmanyw.c` | menus are never shown to the driver |
| Video memory stays lost when a process is ended with `TerminateProcess` | `glkill.c` | `GfxExEnding` |
| Shows the whole picture once per visible rectangle | `glcover.c` | swap hints |
| Draws everything with the processor while a texture with a LOD limit is in use (0.1 pictures per second in Minecraft 1.12) | `glmaxlvl.c` | the limit becomes `GL_TEXTURE_MAX_LEVEL` |
| Reading back a small area may return the result of the read before | `glread.c` | small areas are read twice |
| After a change of size by another process, `SwapBuffers` fails and the old height stays | `rszt.c` | the context is let go and taken back |
| **Hangs for ever while it copies a large picture out of the back buffer** (`glCopyTexSubImage2D`), about one time in three while a heavy web page loads | seen in 13 recorded hangs; `glrdfmt.c` measures the ways | the chip has to be ready before and after every such copy (5.5) |
| Keeps the graphics memory of a program that was ended from outside, until Windows restarts. When little is left, it draws with the processor: about 110 ms for every picture | `glkill.c` | see `opengl/README.md`; if a program ended that way and everything is slow since, restart Windows |
| Waits for itself when a thread starts while another one draws | - | the driver gets no notices of new threads |

## 9 Limits

- **Cards:** only the Mobility Radeon 9000 with 32 MB is tested. The Radeon 8500, 9000, 9100, 9200 and 9250 are closely related. Cards without ATI_fragment_shader get no video colours; for NVIDIA's GeForce 3 and 4 Ti
  that part would have to be written with register combiners.
- **Programs:** the Direct3D 9 layer knows Mypal 78's shaders, no others. The browser part is tested with Chromium 159.
- **Shaders:** a program that mixes several textures in one shader (other than video) gets the first one only; logged. WebGL is not tested and will mostly not work.
- **Blending** that needs the picture behind (some CSS blend modes) is left out.
- **Memory:** a large canvas (more than 65536 pixels) can lose parts if the card is full.
- **Speed:** decoding stays on the processor.

## 10 Switches and logs

Environment variables, meant for tests:

| Variable | Effect |
|---|---|
| `GFXEX_GL32` = 0 / 1 / 2 | the OpenGL 3.2 part: never / always / for ANGLE on any driver |
| `GFXEX_FBO` = 0 / 1 / 2 / 3 | framebuffer objects for games: off / on / on, whatever the driver has / the direct way too |
| `GFXEX_GL20` = 0 / 1 / 2 | OpenGL 2.0 for cocos2d-x: off / on / on, whatever the driver has |
| `GFXEX_DIRECT=0` | no direct way for a framebuffer as large as the window |
| `GFXEX_AREA` = 0 / 1 | the drawing area: never / also without a host that announces itself |
| `GFXEX_KEEP=1` | every framebuffer is read back and handed over |
| `GFXEX_HINT` = n | everything is shown after n ms (1000); 0: always |
| `GFXEX_FBCOPY` = 0 / 1 / 2 | copies out of the back buffer: as they are / read back and handed over instead / the chip is ready before and after (default on Windows 98) |
| `GFXEX_SAME=0` | framebuffers that have not changed are copied again all the same |
| `GFXEX_MEMO` = 0 / 2 | results of shaders are not kept / kept and compared with a new calculation |
| `GFXEX_JIT` = 0 / 2 | shaders are not turned into machine code / every result is compared with the slow way |
| `GFXEX_PACE` = ms | shortest time between two pictures while no film runs and nobody uses the mouse or keyboard (70); 0: off |
| `GFXEX_CALM=0` | the chip does not have to finish before memory on the card is given back |
| `GFXEX_STAT=1` | pictures, draw calls and times, in the log |

Logs: `GFXEX_OGL.LOG` and `GFXEX_D3D9.LOG`, beside the DLL, or in the folder for temporary files if that is not writable. They contain the path of the program, the driver's name and version, sizes and times, and the text
of shaders the layer could not deal with. No addresses of web pages, no page contents. Nothing is sent anywhere.

## 11 Building and testing

MinGW-w64 for i686 and Python 3: `./build.sh` builds everything into `build/`, `./build_ogl.sh` only the OpenGL layer and `GFXRUN.EXE`. The DLLs are made for Windows 98: subsystem 4.0, no SSE, imports from `KERNEL32`, `USER32`, `GDI32`
(and `ADVAPI32`, `MSVCRT`) only.

The layer's tests run anywhere, also under Wine, and compare pixels:

```
GFXEX_FBO=3 DIRTEST.EXE gfxogl.dll out.txt                   48 checks
GFXEX_FBO=2 FBOTEST.EXE gfxogl.dll out.txt                   77
GFXEX_FBO=2 GFXEX_GL20=2 GLSLTEST.EXE gfxogl.dll out.txt    355
GFXEX_GL32=1 CLRTEST.EXE gfxogl.dll out.txt                   7
GFXEX_GL32=1 GFXEX_AREA=1 AREATEST.EXE gfxogl.dll out.txt    35
```

The test programs of section 8 need the real card and driver. All of them are ready to run in [../tools/bin](../tools/bin/).

## 12 Source files

| File | Contents |
|---|---|
| `d3d9/gfxd3d9.c` | the Direct3D 9 layer |
| `d3d9/gecko_ps14.h`, `gen_ps14.py` | the 12 translations, and the assembler for them |
| `d3d9/gfxsetup.c` | `GFXSETUP.EXE` |
| `opengl/gfxogl.c` | the OpenGL layer: forwarding, log, loading, the end of a process; includes the three parts below |
| `opengl/ogl_fbo.c`, `ogl_glsl.c`, `ogl_gl32.c` | framebuffer objects; OpenGL 2.0 for cocos2d-x; OpenGL 3.2 for ANGLE |
| `opengl/ogl_jit.c` | shaders as machine code for the processor |
| `opengl/gfxrun.c` | `GFXRUN.EXE` |
| `opengl/gen_oglfwd.py`, `opengl32_exports.txt` | make the jump thunks |
| `tools/`, `d3d9/tools/` | measuring and test programs |
