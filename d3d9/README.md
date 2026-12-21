# GfxEx - Direct3D 9 layer

A `d3d9.dll` stand-in for DirectX 8-class cards (first target: Mobility Radeon 9000, Windows 98 SE, DirectX 9.0c).
`GFXSETUP.EXE` installs it as `d3d9.dll` in a program's own folder, which works on every Windows version from 98 on
(see the [main README](../README.md#how-it-plugs-in)). It forwards to the system `d3d9.dll` and, for listed programs
on pixel-shader-1.4 hardware only, closes the one gap Mypal 78's Direct3D 9 compositor hits:

1. reports vertex/pixel shader 2.0 in `GetDeviceCaps`;
2. creates devices with software vertex processing, so vs_2_0 runs in the DirectX runtime on the CPU (the compositor
   draws a few quads per frame);
3. translates the compositor's precompiled ps_2_0 pixel shaders to ps_1_4 (6 textures, 2 phases, range +-8); what
   does not fit fails cleanly.

Stages (design: [../docs/DESIGN.md section 2a](../docs/DESIGN.md)):
- **Stage 1:** report 2.0 and log every CreatePixelShader/CreateVertexShader with its bytecode - the exact shader set.
- **Stage 2:** the ps_2_0 -> ps_1_4 translator for that set; software vertex processing.
- **Gate:** about:support shows the Direct3D 9 compositor; pages and video draw correctly; 30 minutes stable; a
  profile shows the compositor's CPU share gone.

## Stage 1 result (2026-12-19, a real Windows 98 SE PC, Mobility Radeon 9000, KernelEx-NG D3D9Layer)

`gfxd3d9.dll` (stage 1: forward everything, report VS/PS 2.0, software vertex processing, log shaders) works:
- the layer gets loaded for modern programs (bare name and SYSTEM path), loads the real SYSTEM\D3D9.DLL itself, and
  Windows 98 programs keep the real d3d9.dll with VS 1.1 / PS 1.4;
- Mypal 78's Direct3D 9 compositor passes its capability check for the first time, creates its device (flags
  0x46 hardware vertex processing -> 0x26 software) and its vs_2_0 layer shader (accepted, runs in software);
- it then stops at the first pixel shader: "[D3D9] failed to create a critical resource (shader) codeRGBShaderPS:
  0x8876086c" (the runtime refuses ps_2_0 on ps_1_4 hardware) and falls back to Basic compositing. No crash.

Mypal stops at the first refused shader, so the full set was taken from xul.dll (`tools/extract_shaders.py`, then
`tools/shdis.c` = D3DXDisassembleShader on the test PC): 2 vs_2_0 + 12 ps_2_0, 1-16 instruction slots each:

| Pixel shader (each also with a mask variant) | Work | ps_1_4 plan |
|---|---|---|
| Solid colour | `mov oC0, c0` | direct |
| RGB (alpha forced to 1) / RGBA | 1 texld x opacity | direct |
| Component alpha pass 1 / pass 2 | 2 texld, add/sub, mul | direct |
| YCbCr -> RGB | 3 texld (.w of L8/A8 planes), bias, 3x dp3 with the colour matrix | matrix entries reach ~2.0 > ps_1_4's constant range [-1, 1]: pre-scale the constants by 1/4 when they are set, `_x4` on the dp3 results |
| Mask variants | + `rcp t1.z`, `mul t1.xy`, texld of the mask, multiply | the divide becomes a ps_1_4 texture-coordinate modifier (planned `_dz`, now `_dw`: see NPOT masks below); YCbCr+mask uses 4 of 6 samplers |

Stage 2 translates exactly these 12 (matched by their bytecode), remapping their constants as needed.

## Stage 2 result (2026-12-19, same PC)

All 12 shaders run as ps_1_4 versions (`gecko_ps14.h`, assembled at run time with D3DX from the DirectX 9.0c
redistributable). Mypal 78 composites pages and video with Direct3D 9; SMPTE colour bars played through it match
the software (Basic) compositor within 4 levels inside each bar, with edges up to a pixel apart because the two
scale differently. `tools/ps14test.c` checks each translation against the original's maths (18/18 on the card).
`tools/yuvtest.c` draws the YCbCr path the way Gecko does: A8 planes, SYSTEMMEM -> DEFAULT uploads, linear filter.

What the card needed besides the translation:

- **No A8 textures:** the layer creates L8 instead, and the shaders read `.b` in place of `.a` for those stages.
- **NPOT texture coordinates are scaled per coordinate register** (`npottest`): every stage gets its own register.
  The layer gives the program's vertex shaders a twin that writes `oT0` to `oT0..oT3` and the mask's `oT1` to `oT4`
  and `oT5`, each with a scale and an offset (normally 1 and 0) from `c240..c245`. Shaders that use `r9` and up, `c240`
  and up, relative addressing or flow control get no twin (logged); Gecko's two do not.
- **NPOT dimensions leak between texture stages** (`npot2test`, `npotpair`, `npotmat`; Windows 98 Catalyst driver):
  - Stage N samples with the dimensions of the texture on stage (N+2) mod 6 when that texture is smaller.
  - A power-of-two texture reads wrongly when an NPOT texture is on a stage of its parity class ({0,2,4} or {1,3,5}).
  - This is what made the video's luma wrong: the 640x360 Y plane on stage 0 was cut to the 320x180 size of Cr on stage 2.
  - The translations therefore sample on other stages: Cr on 3, onWhite on 2, masks on 5 (4 with solid colour and YCbCr). The layer
    keeps the program's texture and sampler-state bindings and puts them on those hardware stages at each draw,
    leaving the stages a translation does not use empty (not enough by itself, see the next point). GetTexture and GetSamplerState return the program's values.
  - A mask on YCbCr video comes in two layouts, chosen at each draw: one for a mask that fits inside the Y
    plane's size and one for a mask wider or higher than it (each chroma plane then shares its class with a larger
    texture). Known limit: when only one of mask and Y plane is POT, the picture is still wrong; the layer logs that
    once.
- **An NPOT texture's coordinate scale can stay behind** (`tiletest`): the driver multiplies NPOT coordinates by the
  texture's size and sets that scale for other stages of the class too. It takes it back only on a stage that read an
  NPOT texture in the draw just before. A power-of-two texture on any other stage was sampled with the old scale: its
  edge texels showed as black and white lines (512x512 page tiles after a masked draw, e.g. YouTube's sidebar; 32 of
  676 pairs of draws). Unbinding or rebinding textures, shaders or sampler states does not clear it. Before a draw
  that reads a power-of-two texture (when shaders or textures changed since the last draw, and once any NPOT texture was
  read), the layer therefore draws one 2x2 pixel triangle with colour and depth writes off
  that reads a 12x12 texture on all six stages. No measurable cost at about 20 a frame.
- **A larger texture in the class moves the clamp edge** (`edgetest`): stage N clamps at the edge of the texture on
  stage (N+2) mod 6 when that one is larger, so the outermost half texel of the smaller texture was mixed with whatever
  lay behind it in memory: a coloured line, 1 to 3 pixels wide, at the right and bottom edges of masked video. For such a
  texture the twin's scale and offset move the coordinates inwards by half a texel at each edge.
- **NPOT masks must be read straight from a coordinate register** (`masktest`): copied into a register first
  (`texcrd`, then `texld rN, rN_dz`), an NPOT mask came out as one value for the whole picture. Video in a player with
  rounded corners, such as YouTube's, did not show at all in 0.1.0. The masks now use `texld rN, tN_dw.xyw`.
- **NPOT textures only fit in the card's own memory** (`masktest`): about 15 MB of the 32 MB at 1400x1050 in 32-bit
  colour, never in AGP memory. The third window-sized texture failed with `D3DERR_OUTOFVIDEOMEMORY` while 134 MB were
  reported free, and that part of the page stayed blank. The page textures the program only fills and samples are now created
  in `D3DPOOL_MANAGED`, so they make room for each other (video planes and masks, one byte per texel, stay in
  `D3DPOOL_DEFAULT` and are managed only when that fails); the layer does the `UpdateSurface` / `UpdateTexture` calls
  the runtime refuses for that pool. Cost: a copy of each such texture in system memory.
- State blocks are wrapped: Capture and CreateStateBlock first put the program's own stage state back on the
  hardware, and Apply reads the stages, shaders and constants back into the layer's shadow.

## Which programs the layer changes

The translations cover one shader set (Gecko's compositor in Mypal 78), so raising the caps for any other program
would make it pick shaders that cannot run. The layer therefore changes behaviour only for the programs named in
`HKLM\Software\GfxEx\D3D9` "Programs" (exe names separated by `;`, e.g. `mypal.exe`). Every other process loading
it gets the real d3d9.dll unchanged, without a log. For listed programs on hardware with pixel shader 1.4 but not 2.0
(ATI R200 family; every other GPU gets pure forwarding):

- caps report shader 2.0, A8 textures become L8, and textures the program only fills and samples are managed ones;
- a tiny invisible draw precedes draws that read a power-of-two texture (see above);
- vertex processing is forced to software only when the hardware lacks vertex shader 2.0;
- each vertex shader that allows it also gets a twin with per-stage coordinates. The twin is bound only while a translated pixel
  shader is bound, and the program's own shader is used otherwise.

## Phase 3 result (2026-12-20, same PC)

- **Stability:**
  - Mypal 78 ran `stab.html` for 30 minutes: all six clips in turn, 38 switches, page scrolling.
  - 37,203 frames, no crash, no errors.
  - Committed memory flat (236-239 MB) and back to the baseline after closing.
- **CPU:** Windows 98's CPU-load counter (KEXPROF, 60 s of the 480p H.264 clip) averaged:
  - GPU compositing: 39-52%;
  - Basic (CPU) compositing: 89-92%.

  Gecko's Compositor thread did most of the CPU-mode work: scaling, YUV->RGB, GDI blits.
- **Dropped frames, 3 clean runs per mode (about 1200 frames per clip):**

| Clip | GPU (D3D9 layer) | Basic (CPU) |
|---|---|---|
| H.264 360p | 201, 199 | 345, 220 |
| H.264 480p | 172, 218, 193 | 222, 413, 265 |
| H.264 720p | 486, 435, 413 (real time) | 510, 467, 593 (fell behind in 2 of 3) |
| VP9 360p | 213, 159, 180 | 44, 41, 263 |
| VP9 480p | 355, 460, 395 | 132, 137, 438 |

  Investigated afterwards (statistics mode, `Stats`="1"):
  - The D3D9 work is not the bottleneck: all calls together take about 80 ms per second, and Gecko attempts about
    60 composites per second.
  - The test clips carry 6-channel 48 kHz audio, and Gecko's playback clock follows the audio output, even when
    muted. On this PC, 40 s clips WITH audio took 52-63 s to play in both modes.
  - The same clips with the audio track removed (stream copy) play in real time (40.3 s) and drop:

| Clip, no audio | GPU (D3D9 layer) | Basic (CPU) |
|---|---|---|
| H.264 480p | 4 | 2 |
| H.264 720p | 46 | 548 |
| VP9 360p | 0 | 1 |
| VP9 480p | 167 | 391 |

  So the stutter with these clips comes from the audio path on Windows 98, not from video compositing. With that
  out of the way, GPU compositing makes 720p H.264 nearly smooth, and halves the drops of 480p VP9.

  Re-measured WITH audio after the KernelEx-NG audio fix (branch `mypal-audio`: the SoundMAX driver needs about
  200 ms queued to play at full rate; Gecko's audio clock position is now exact). Original clips, sound on, 1202 frames:

| Clip, with audio | GPU (D3D9 layer) | Basic (CPU) |
|---|---|---|
| H.264 360p | 0 dropped, 40.7 s | 2 dropped, 40.4 s |
| H.264 480p | 1 dropped, 40.3 s | 0 dropped, 40.4 s |
| H.264 720p | 157 dropped, 40.6 s | 605 dropped, still playing at 35.8 s of 40 after 74 s (slower than real time) |
| VP9 360p | 5 dropped, 40.3 s | 34 dropped, 43.8 s |
| VP9 480p | 366 dropped, 40.7 s | 424 dropped, still playing at 39.5 s after 74 s |

  With the audio fix, every clip plays in real time with the layer; without it, 720p H.264 and 480p VP9 fall behind.
  720p H.264 (13% dropped) and 480p VP9 (30%) are limited by the 1.6 GHz CPU decoding them, not by compositing.
- **Shutdown:** Mypal 78 sometimes does not finish closing; Gecko's shutdown terminator ends it. This happens with
  the layer off too (2 of 5 closes off, 1 of 5 on), so it is not caused by the layer.
