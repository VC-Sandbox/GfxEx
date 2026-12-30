GfxEx OpenGL layer 0.1.0 - Chromium drawn by an ATI Radeon 9000 on Windows 98 / ME
==================================================================================

You need
  - Windows 98 SE or ME with KernelEx-NG build 223 or later
  - an ATI card with GL_ATI_fragment_shader and its Windows 98 driver. Tested: Mobility Radeon 9000, 32 MB.
    Closely related, not tested: Radeon 8500, 9000, 9100, 9200, 9250.
  - a Chromium browser that runs on your processor. Current versions need SSE3.

Set up
  1. Unzip everything into a folder of its own, for example C:\GfxEx. It has to stay there.
  2. Run GFXRUN.EXE and pick chrome.exe. A shortcut with "(GfxEx)" in its name comes on the desktop.
  3. Close the browser completely, then start it with that shortcut.

Your old shortcut still starts the browser as before.

Remove
  Run  GFXRUN.EXE /u  and delete the folder.

What GFXRUN.EXE does
  It starts the browser with the environment variable KEXNG_OPENGLLAYER (the path of gfxogl.dll; KernelEx-NG
  reads it, for this program only) and with these switches:
    --in-process-gpu --ignore-gpu-blocklist --use-gl=angle --use-angle=gl
    --disable-direct-composition --disable-gpu-rasterization
  It writes nothing into the browser's folder, the Windows folder or the registry.

Good to know
  - A film in a window that is not in front runs at about 5 pictures per second.
  - YouTube: AV1 is much slower than VP9 or H.264, the processor decodes it.
  - After many starts of the browser, large pictures can fail in other programs (Windows 98 runs out of
    a table that all programs share). Restart Windows then.
  - gfxogl.dll writes a log, GFXEX_OGL.LOG, into its folder. Add it when you report a problem.

Licence: GNU LGPL 2.1 (LICENSE.TXT). Source: https://github.com/VC-Sandbox/GfxEx, tag opengl-0.1.0
