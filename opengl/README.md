# GfxEx - OpenGL layer

An `opengl32.dll` stand-in that offers OpenGL 2.0 (GLSL shaders, framebuffer objects) on drivers that stop at
OpenGL 1.3 with vendor shader extensions (first target: Mobility Radeon 9000, ATI_fragment_shader +
ARB_vertex_program). Like the Direct3D 9 layer it is installed as `opengl32.dll` in the program's own folder (for Java
programs, the folder of the `javaw.exe` that runs them), so it needs no KernelEx hook.

How the layer works as a whole is described in [../docs/HOW-IT-WORKS.md](../docs/HOW-IT-WORKS.md) (Chromium: sections 5 and 6). This file is the record of what was found and measured, in order.
For Chromium it is not copied anywhere: `GFXRUN.EXE` and KernelEx-NG load it.

**Stage 1 (observe), 2026-12-20:** `gfxogl.dll` forwards all 368 exports of Windows 98's `opengl32.dll` through jump
thunks (`gen_oglfwd.py` -> `ogl_thunks.S`; resolved on first call, so no argument counts are needed) and logs to
`GFXEX_OGL.LOG`: pixel formats, contexts, each `glGetString` answer and every function looked up with
`wglGetProcAddress`, marked `yes` or `MISSING` in the driver. Real Windows 98 SE PC (ATI driver 1.3.4067):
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

## First driver workaround: texture LOD limits (2026-12-20)

Minecraft 1.12.2 needs only OpenGL 1.3, but ran at 0.1-0.3 fps in its main menu on ATI's last Windows 9x driver
(1.3.4067, Mobility Radeon 9000): 98 % of the time was spent in `glDrawArrays` / `glClear`, about 550 ms for one clear of
an 854x480 window. Cause, found by changing one thing at a time inside the game: while a texture whose
`GL_TEXTURE_MIN_LOD` / `GL_TEXTURE_MAX_LOD` is not the default is in use, the driver draws everything in software.
`GL_TEXTURE_MAX_LEVEL` has no such effect. `tools/glmaxlvl.c` shows it alone: clear 525 ms with `MAX_LOD` 4, 1.5 ms with
`MAX_LEVEL` 4, same colours (with `MAX_LOD` 0 the driver also draws a wrong colour).

On that driver only (vendor "ATI", version "Win9x"), `gfxogl.dll` turns `MAX_LOD` n into `MAX_LEVEL` and drops `MIN_LOD`.
Same PC, 1.12.2 at the lightest settings: menu 13-16 fps, world loads in 20 s instead of 2-5 minutes, 24-28 fps in the
world (limit 30). The layer still logs, and tests itself once when it sees three clears of over 100 ms in a row.
Limits: `glGetTexParameter` reports the driver's values, `MIN_LOD` above 0 is not honoured, 2D textures only.

## Framebuffer objects and non-power-of-two textures (2026-12-22, `ogl_fbo.c`)

Minecraft 1.13 and 1.14 stop on this driver with "The driver does not appear to support framebuffer objects". The layer adds
`GL_EXT_framebuffer_object`: the program draws into the window's back buffer, and when it leaves the framebuffer the
picture is copied into its texture on the card. The window's sizes are not powers of two, which the driver refuses for
textures, so such textures are made in the next power-of-two size and their coordinates scaled by the texture matrix.
**Direct way (2026-12-28).** Minecraft draws the whole picture into one framebuffer as large as the window and then that texture over
the window. The picture is in the back buffer already, so the layer leaves that last draw out and copies nothing; the commands the card gets are
then nearly those of 1.12, which has no framebuffer. Anything else the program does with the texture or the window (screenshots, a second
framebuffer, blending, drawing over it) makes the copy first, as before. It needs a back buffer that keeps its picture at SwapBuffers: the layer
measures that in the first frames. `GFXEX_DIRECT=0` switches it off. `tools/dirtest.c` checks 48 results.

Only programs that stop without framebuffer objects get this (LWJGL 3 or cocos2d-x; `GFXEX_FBO=1` / `0` forces it on or
off). Limits: no framebuffer larger than the window, one colour texture, depth is lost when changing framebuffers.
`tools/fbotest.c` checks 77 results; under Wine all are right with the layer (`GFXEX_FBO=2`) and with the driver's own.

## Video memory of a process that is ended hard (2026-12-29)

ATI's Windows 98 driver (Radeon 9000) gives a context's window buffers back only in its own DllMain when the process ends. TerminateProcess
runs no DllMain on Windows 98, so the video memory stays lost until Windows is restarted. `tools/glkill.c` shows it: 5.5 of 5.5 MB lost after
TerminateProcess; with the context deleted first, 1.4 MB (the window buffers) still lost; deleted and the driver's DllMain run: nothing lost.

The layer therefore exports `GfxExEnding` (stdcall, no arguments). A host that knows a process is about to end itself calls it on that thread
right before TerminateProcess; KernelEx-NG does. It lets the calling thread's context go, deletes the program's contexts and runs the vendor
driver's DllMain with DLL_PROCESS_DETACH. The process must not use OpenGL afterwards. Whether it runs on Windows 98 it tells by the address of KERNEL32, not by GetVersion (KernelEx can tell a program that it runs on Windows 10). It does nothing on NT and when there is no context.

When another thread has a context current (a browser's drawing thread always has), the driver's DllMain alone gives everything back, but that thread must
not be inside the driver. It is stopped when neither its position nor a return address on its stack lies in the driver, opengl32 or this layer, or it stops by
itself at its next texture change or SwapBuffers. That may take 400 ms, the driver's DllMain 1 s; if either fails, the threads go on and the memory stays lost.
The driver gets no thread notices after that (it faults on them). Measured: 0 to 9 ms, nothing lost, also while drawing without a pause.

KernelEx-NG also calls it when another program ends this one. Chromium's crash handler does that with a crashed browser: 22 of 25 MB stayed lost,
now nothing (crashed on purpose 4 times, with a film playing and paused). Ending a program with Ctrl+Alt+Del is not covered.

## Menus and bubbles: drawn in a hidden window, shown with GDI (2026-12-29)

ATI's Windows 98 driver has room for ten windows in a process and forgets one only when it is destroyed by a thread that has had a context on. A browser makes
and destroys its menus on another thread than the one that draws. From the tenth menu on the driver drew with the processor (29 ms for a clear instead of
0.6), wrong, and in the end faulted in SwapBuffers. `tools/glmanyw.c` shows it, and that nothing the drawing thread does helps. Making the driver watch the other
thread does help, but then the two threads wait for each other inside the driver after a while.

So the driver never gets to know those windows (popups without a sizing frame, up to 512x800). They are drawn in the lower left corner of the window that ANGLE
keeps hidden (made 512x800 instead of the default size, which took up to 6 of the card's 25 MB), read back and put on the screen with GDI: about 8 ms for 342x363,
and they seldom change. The host has to call the layer around the program's SwapBuffers, which goes to GDI and past the layer: `GfxExShowing(HDC)` before it, then
`BOOL GfxExShow(HDC)`; TRUE means the picture is on the screen and SwapBuffers must not be called. KernelEx-NG does that after build 221; with an older one these windows
get buffers of their own, as before, and the limit is there. Checked with Chromium 159: a bubble and a menu opened in turn, 45 times each, every picture the same.

Two more things of this driver:

- A framebuffer is drawn in the back buffer of the window that is on. Chromium starts one before it goes to another window; it is now finished before the change.
  Before, the first window's picture was put back in the second (page text in a bubble).
- The driver takes a lock of its own in its DllMain for every new thread, under the loader's lock, while the drawing thread inside the driver holds the one and wants the
  other: the browser hung at its start now and then. ANGLE's programs draw on one thread, so the driver gets no notices of new threads any more.

`tools/glread.c`: a glReadPixels of a single pixel may return the result of the read before (1.8 %); whole windows never did. Small ones are read twice.

## A drawing area that keeps its size (2026-12-30)

Framebuffer objects are drawn in the back buffer and copied into their textures. When the window changes its size while a program does that, ATI's Windows 98
driver loses its command buffers and in the end waits for a free one for ever, with an idle chip. `tools/glresize.c` shows it without this layer: stuck after
3 to 9 changes, always when the window grows; without copies, or without changes of size, it is fine. Chromium hung after eight to ten films in full screen.
glFinish, a new context, a swap first, copies in another window and other ways to copy do not help. A window that keeps its size does (60 changes).

So a window with a sizing frame gets a child window as large as the screen, class `GfxExArea`, and the picture is drawn there. It is never made larger or smaller,
only moved, so that its lower edge stays at the window's lower edge, from where OpenGL counts; the window cuts off the rest. It is disabled (the mouse goes to the
program's window) and belongs to a thread of its own that answers Windows. The layer shows the picture in `GfxExShow`. It has to know before the first window that the host
calls that: KernelEx-NG after build 222 sets the environment variable `KEXNG_GLSHOW=1`. Without it everything is as before. `GFXEX_AREA=0` / `1`: never / always (tests).
Checked with Chromium 159: 82 times into full screen and out in one session, each time as fast as the first; menus and bubbles as before. `tools/areatest.c` (its
pictures stay black under Wine).

There is one area, with one context, for all windows. Two do not fit on a card with 32 MB (the driver then draws the second one with the processor, a second for a clear), and
two contexts are one of the ways copied textures lose parts (below). The window in front has the area; another one is drawn in the same back buffer, read back and shown with
GDI, as menus are. That is slow for a film (5 to 7 pictures per second at 1077x896), but such a window is mostly still. When a window is destroyed, a hook on its thread
puts the area into a hidden window first, so the driver never sees a drawing window go. Nobody waits for the area to move: SetParent waits for the threads of both windows, and
those may wait for the one that draws (it stood still for up to 14 s). A window that comes to the front shows its first picture with GDI, the area follows, and every picture
begins with a look at where it is. Two windows with a film and a 900x420 canvas: 4.9 MB of the card free, the film in front 24
pictures per second.

The driver takes new memory for the area when it comes into another window. If the card is full just then, it draws with the processor from there on; the layer notices it (a
clear takes 450 ms instead of 1), gives its masks away and puts the area in once more. 96 windows opened and closed in four sessions with the final version: not needed.

## Copied textures that lose parts (2026-12-30)

The same driver keeps a texture that was filled by glCopyTexSubImage2D only on the card. When it moves it from there, or gives it back, a texture with rows of 1024 bytes and more
loses parts in bricks of 64 texels: a third at 256 texels, two thirds at 512, everything at 1024. Rows of up to 512 bytes and textures that were handed over are safe.
`tools/glback.c` and `glback2.c` show it every time. In Chromium the glow round a YouTube film in full screen had white and orange blocks: old contents of the card's memory.
Copies of up to 65536 pixels into a texture wider than 128 are therefore read back and handed over (0.9 ms at 130x130, 3 ms at 256x256). Larger ones are still copied, they
would take too long (14 ms at 512x512) and are mostly new in every picture; a large canvas can lose parts if the card is full.

## Other corrections (2026-12-30)

- A framebuffer that begins with a clear of the stencil alone, or with some colours masked, kept pieces of the window (`tools/clrtest.c`, `GFXEX_GL32=1`).
- glReadPixels of a framebuffer that is not in the back buffer at that moment read the window.
- Framebuffers larger than the window, and a second large one in the same picture, are drawn at a half or a quarter of their size instead of being left out.
- Gradients with several stops are worked out at about 2000 places instead of at the corners.
- When a window is destroyed while its DC is current, Windows may give the DC to another window; the layer then took the context back with that one and lost it.

## Covered windows: only the changed part is shown (2026-12-29)

ATI's Windows 98 driver (Radeon 9000) puts the whole picture on the screen once for every rectangle of the window's visible part. `tools/glcover.c`,
1080x800: 3.4 ms alone, 8.7 ms under a small window, 61 ms under a window with round corners (16 rectangles), 103 ms with 28. A Chromium
menu or bubble has round corners, so a film under it lost half of its pictures. glCopyPixels to the front buffer shows nothing on this driver.

The driver supports GL_WIN_swap_hint (`glAddSwapHintRectWIN`): it then shows only that part. The layer notes every step of the drawing (a checksum of
all that goes into it, and where it falls), compares it with the picture before, and hints the area that differs. Only while something lies over the
window; everything is shown when the visible part has changed, when no step differs, and once a second. Small textures handed over again unchanged and
small framebuffers drawn again with the same steps do not count as changed. `GFXEX_HINT=0` switches it off, another number is the interval in ms;
`GFXEX_STAT=1` logs pictures, draw calls and the steps that differ. Measured in Chromium with a 360p film: menu open 12.9 -> 23.7 pictures per second,
bubble open (32 rectangles) 13.1 -> 20.7, nothing over it 23.9 as before.

## The chip stops while a picture is copied (2027-01-02)

Chromium on a heavy page hung the whole PC about one time in three: the chip's command read pointer stood still, RBBM_STATUS said busy. A monitor program saved the chip's command queue 13 times at that
moment. Each time the chip was drawing the back buffer into a buffer in main memory whose row length was exactly the width of the picture to be copied: the driver's own detour for `glCopyTexSubImage2D`.
It was not the texture's own memory, not a full card (that was the first guess), not AGP, and not the sound. `glAreTexturesResident` always says yes and is no help.

`cardcopy()` now waits for the chip before and after each copy. Reading the picture back and handing it over works as well, but takes 14 ms instead of 3 for 672x416 (`tools/glrdfmt.c`; other pixel
formats than 8888 take 200 ms). Small programs (`glfill.c`, `glstress.c`) did not bring the hang about, only the real browser did.

Measuring on ATI's driver: check first that the card's memory is free. After a few hard ends of the browser 19 of 25 MB were lost, and every picture took 110 ms until Windows was restarted.

## OpenGL 2.0 for cocos2d-x 2.x games (2026-12-22, `ogl_glsl.c`)

These games (Geometry Dash for one) draw everything with eight tiny GLSL programs: position x matrix, a colour, one texture.
The fixed functions of OpenGL 1.x do exactly that, so the layer recognises each program by its text (names and layout may
differ) and hands its attributes, matrix, colour and alpha limit to the fixed functions; nothing is compiled. An unknown fragment
shader is drawn as colour x texture and logged. Active only when `libcocos2d.dll` is loaded and the driver has no GLSL
(`GFXEX_GL20=1` / `0` forces it). `tools/glsltest.c` checks 355 results (three times: each time in a new context), with its own and with the engine's original
sources: all right under Wine, the same as the driver's own GLSL. Its first version (48 checks) also passed on the card; not yet tried with a game there.
ATI's Windows 98 driver sometimes loses the first draw from a buffer object in a process (also without this layer), so one
failed "vbo" or "buffers" check in the first context is the driver, not the layer.

Tools: `glpfspeed.c` (clear / quad / swap time of every pixel format), `glstress.c` (long GPU load), `glmaxlvl.c`.
