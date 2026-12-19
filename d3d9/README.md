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

No code yet.
