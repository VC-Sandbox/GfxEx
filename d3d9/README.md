# GfxEx - Direct3D 9 layer

A `d3d9.dll` stand-in for DirectX 8-class cards (first target: Mobility Radeon 9000, Windows 98 SE, DirectX 9.0c).
It forwards to the system `d3d9.dll` and closes the one gap Mypal 78's Direct3D 9 compositor hits:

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

## Stage 1 result (2026-12-19, Test PC, Mobility Radeon 9000, Windows 98 SE + KernelEx-NG D3D9Layer)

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
| Mask variants | + `rcp t1.z`, `mul t1.xy`, texld of the mask, multiply | the divide becomes ps_1_4's `_dz` texture-coordinate modifier; YCbCr+mask uses 4 of 6 samplers |

Stage 2 translates exactly these 12 (matched by their bytecode), remapping their constants as needed.
