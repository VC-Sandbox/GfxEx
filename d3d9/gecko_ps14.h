/*
 * gecko_ps14.h - ps_1_4 versions of the pixel shaders of Gecko's Direct3D 9 compositor (LayerManagerD3D9 /
 * CompositorD3D9, as compiled into Mypal 78's xul.dll). Our own assembly, written from what each original computes;
 * the originals are matched by the FNV-1a hash of their token stream (gfxd3d9.c shader_hash).
 *
 * ps_1_4 rules used here: texld rN samples stage N (rN = sampler sN of the original); "tM_dz.xyz" divides by z (the
 * mask's projective coordinates: the originals do rcp t1.z / mul t1.xy); constants are clamped to [-1, 1], so the
 * YCbCr colour matrix (entries up to ~2.1) is uploaded divided by 4 and the dp3 results use _x4; at most 6 texture
 * and 8 arithmetic instructions per phase; the output is r0.
 *
 * Constants set by the program: c0 = opacity (.x) or the solid colour; c1..c3 = YUV matrix rows (YCbCr only).
 *
 * Measured on the Radeon 9000 (ps14test): the assembler allows _dz on texld only with an r# source (phase 2), so the
 * mask's coordinates are copied in phase 1 (texcrd) and everything else happens in phase 2 - which also avoids
 * ps_1_4 dropping the alpha of temporaries at the phase boundary. The card has no A8 textures: the layer creates L8
 * instead (same one byte per texel) and "%An" below becomes ".b" for a stage holding such a stand-in (L8 samples as
 * L,L,L,1), ".a" otherwise.
 */
#ifndef GECKO_PS14_H
#define GECKO_PS14_H

#define PS14_SCALE_C1_C3 1          /* upload the program's c1..c3 divided by 4 while this shader is bound */

typedef struct { unsigned long hash; const char *name; unsigned flags; const char *asm14; } gecko_ps14;

static const gecko_ps14 GECKO_PS14[] = {
    /* RGB: colour x opacity, alpha = opacity */
    { 0xfe7ec67fUL, "RGBShaderPS", 0,
      "ps_1_4\n"
      "texld r0, t0\n"
      "mul r0.rgb, r0, c0.r\n"
      "+mov r0.a, c0.r\n" },
    /* RGBA: (colour, alpha) x opacity */
    { 0x63e65275UL, "RGBAShaderPS", 0,
      "ps_1_4\n"
      "texld r0, t0\n"
      "mul r0, r0, c0.r\n" },
    /* component alpha, pass 1: rgb = (black - white + 1) x opacity, a = resulting green */
    { 0x43f739daUL, "ComponentPass1ShaderPS", 0,
      "ps_1_4\n"
      "def c1, 1.0, 1.0, 1.0, 1.0\n"
      "texld r0, t0\n"
      "texld r1, t0\n"
      "sub r0.rgb, r0, r1\n"
      "add r0.rgb, r0, c1\n"
      "mul r0.rgb, r0, c0.r\n"
      "mov r0.a, r0.g\n" },
    /* component alpha, pass 2: rgb = black x opacity, a = (black.g - white.g + 1) x opacity */
    { 0x0c1e49b9UL, "ComponentPass2ShaderPS", 0,
      "ps_1_4\n"
      "def c1, 1.0, 1.0, 1.0, 1.0\n"
      "texld r0, t0\n"
      "texld r1, t0\n"
      "sub r1.a, r0.g, r1.g\n"
      "add r0.a, r1.a, c1.a\n"
      "mul r0, r0, c0.r\n" },
    /* YCbCr: Y/Cb/Cr from the planes' alpha, bias, colour matrix (c1..c3, uploaded / 4), alpha 1, x opacity */
    { 0x0de4ede9UL, "YCbCrShaderPS", PS14_SCALE_C1_C3,
      "ps_1_4\n"
      "def c4, -0.0627499968, -0.50195998, -0.50195998, 1.0\n"
      "texld r0, t0\n"
      "texld r1, t0\n"
      "texld r2, t0\n"
      "add r4.r, r0%A0, c4.r\n"
      "add r4.g, r1%A1, c4.g\n"
      "add r4.b, r2%A2, c4.b\n"
      "dp3_x4 r5.r, r4, c1\n"
      "dp3_x4 r5.g, r4, c2\n"
      "dp3_x4 r5.b, r4, c3\n"
      "mul r0.rgb, r5, c0.r\n"
      "+mov r0.a, c0.r\n" },
    /* solid colour */
    { 0x0ea1838fUL, "SolidColorShaderPS", 0,
      "ps_1_4\n"
      "mov r0, c0\n" },
    /* the same six with a mask: mask alpha from tN_dz (projective), multiplied in last */
    { 0xe36ce578UL, "RGBShaderPSMask", 0,
      "ps_1_4\n"
      "texcrd r1.rgb, t1.xyz\n"
      "phase\n"
      "texld r0, t0\n"
      "texld r1, r1_dz.xyz\n"
      "mul r0.rgb, r0, c0.r\n"
      "+mov r0.a, c0.r\n"
      "mul r0, r0, r1%A1\n" },
    { 0xec7d08afUL, "RGBAShaderPSMask", 0,
      "ps_1_4\n"
      "texcrd r1.rgb, t1.xyz\n"
      "phase\n"
      "texld r0, t0\n"
      "texld r1, r1_dz.xyz\n"
      "mul r0, r0, c0.r\n"
      "mul r0, r0, r1%A1\n" },
    { 0xbed047c8UL, "ComponentPass1ShaderPSMask", 0,
      "ps_1_4\n"
      "def c1, 1.0, 1.0, 1.0, 1.0\n"
      "texcrd r2.rgb, t1.xyz\n"
      "phase\n"
      "texld r0, t0\n"
      "texld r1, t0\n"
      "texld r2, r2_dz.xyz\n"
      "sub r0.rgb, r0, r1\n"
      "add r0.rgb, r0, c1\n"
      "mul r0.rgb, r0, c0.r\n"
      "mul r0.rgb, r0, r2%A2\n"
      "mov r0.a, r0.g\n" },
    { 0xb9776f2dUL, "ComponentPass2ShaderPSMask", 0,
      "ps_1_4\n"
      "def c1, 1.0, 1.0, 1.0, 1.0\n"
      "texcrd r2.rgb, t1.xyz\n"
      "phase\n"
      "texld r0, t0\n"
      "texld r1, t0\n"
      "texld r2, r2_dz.xyz\n"
      "sub r1.a, r0.g, r1.g\n"
      "add r0.a, r1.a, c1.a\n"
      "mul r0, r0, c0.r\n"
      "mul r0, r0, r2%A2\n" },
    { 0x29ed5dccUL, "YCbCrShaderPSMask", PS14_SCALE_C1_C3,
      "ps_1_4\n"
      "def c4, -0.0627499968, -0.50195998, -0.50195998, 1.0\n"
      "texcrd r3.rgb, t1.xyz\n"
      "phase\n"
      "texld r0, t0\n"
      "texld r1, t0\n"
      "texld r2, t0\n"
      "texld r3, r3_dz.xyz\n"
      "add r4.r, r0%A0, c4.r\n"
      "add r4.g, r1%A1, c4.g\n"
      "add r4.b, r2%A2, c4.b\n"
      "dp3_x4 r5.r, r4, c1\n"
      "dp3_x4 r5.g, r4, c2\n"
      "dp3_x4 r5.b, r4, c3\n"
      "mul r0.rgb, r5, c0.r\n"
      "+mov r0.a, c0.r\n"
      "mul r0, r0, r3%A3\n" },
    { 0x375abd13UL, "SolidColorShaderPSMask", 0,
      "ps_1_4\n"
      "texcrd r0.rgb, t1.xyz\n"
      "phase\n"
      "texld r0, r0_dz.xyz\n"
      "mul r0, c0, r0%A0\n" },
};
#define GECKO_PS14_COUNT (sizeof(GECKO_PS14) / sizeof(GECKO_PS14[0]))

#endif
