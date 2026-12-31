// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mem_guard.h"
#include "world_renderer.h"
#include "shader_cache.h"

#include "flashlight.h"

#include <initializer_list>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#include <unordered_map>
#include <utility>
#include <vector>

#include "../platform/log.h"
#include "../platform/timer.h"
#include "fog_math.h"
#include "infected_tint.h"
#include "lamp_light.h"
#include "tone.h"

namespace render {

// v0.49 VRAM audit (docs/AUDIT_vram.md, phase 6): prop geometry is GL_STATIC_DRAW, which
// vitaGL puts in VRAM while it fits and in its RAM pool after. The map's textures are loaded
// before the geometry (main.cpp), so it is the geometry that spills. GL_DYNAMIC_DRAW (RAM pool
// first) was tried: the c1m1 log showed the GPU ~8 ms slower on the same views.
constexpr unsigned kPropGeometryUsage = GL_STATIC_DRAW;

uint64_t fnv1a(const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

template <class T>
unsigned shared_colors_count(const T* inst, uint32_t n) {
    unsigned c = 0;
    for (uint32_t i = 0; i < n; ++i) c += inst[i].color_shared ? 1u : 0u;
    return c;
}

namespace {

// CG shaders (vitaGL compiles them at runtime through libshacccg). Matrices are uploaded
// column-major with transpose = GL_FALSE and applied as mul(v, M), as in vitaGL's samples.
// uMode: 0 = textured, 1 = flat colour lit, 2 = normals, 3 = flat colour (chunk) lit.
// In non-textured modes the white 1x1 texture is bound, so one shader covers all modes.
//
// Two programs: "base" (one texture) for almost everything, and "blend" (two textures mixed
// by the per-vertex WorldVertexTransition factor) only for MAT_BLEND2 draws. A single shader
// with `if (uBlend > 0.5)` made every pixel fetch both textures on the Vita GPU: the c1m4
// saferoom, which has no blended material, went from 3.8 to 5.2-7.9 ms/frame (task 8 run 1).
// Task 12 (lightmaps): two program sets. "lit" programs (draws with a lightmap page) read the
// page on texture unit 2 at aLightmap and multiply by 2 (pages store half brightness); they do
// no directional lighting. "fake" programs (draws without baked lighting: terrain and props
// until lightmap stages 2-3) are the pre-lightmap shaders and never touch the lightmap
// attribute: a single shared set that read a white page for those draws cost up to 3.7 ms per
// frame on the 300k-triangle highway view (PS Vita 1000, task 12 run 1).
// Task 13a: distance fog. Every program source has /*FOG...*/ markers; init() links each one
// twice, with the markers removed (fog off: exactly the pre-fog shaders) and with them
// replaced by the fog code (expand_fog). The fog set computes the amount per vertex from the
// clip-space w (view depth; Source uses the radial distance, which differs only towards the
// screen edges), f = clamp((w - start) / (end - start), 0, 1) * max density with uFog = (start,
// 1 / (end - start), max density), scales vColor.rgb by 1 - f and puts f in vColor.a; the
// fragment adds uFogColor * f to its final colour (one multiply-add, no extra varying).
// Measured on PS Vita 1000 (task 13a runs 1-2): a single program set with the fog in every
// shader cost 1-3 ms per frame even with density 0 (rooftop 8.4 -> 10.0 ms), because every
// extra fragment instruction costs about 0.3-0.5 ms at 960x544 with overdraw; fog off must not
// pay for it. Passing uFogColor * f as an extra float3 varying cost 2.2-3.9 ms on the
// 200-300k-triangle highway views (run 3), so the amount rides in vColor.a instead.
#define WR_VS_COMMON_IN \
    "    float3 aPosition,\n    float2 aTexCoord,\n    float4 aNormal,\n" \
    "    uniform float4x4 uMVP,\n    uniform float4 uColor,\n    uniform float uMode,\n    uniform float3 uLight,\n/*FOGIN*/"
#define WR_VS_POS "    gl_Position = mul(float4(aPosition, 1.0), uMVP);\n/*FOGCODE*/"

const char* kVsFake =
    "void main(\n" WR_VS_COMMON_IN
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0/*FOGOUT*/)\n"
    "{\n"
    "    float3 n = normalize(aNormal.xyz);\n"
    "    float lit = 0.45 + 0.55 * (0.5 + 0.5 * dot(n, uLight));\n"
    "    float4 c = float4(uColor.rgb * lit, uColor.a);\n"
    "    if (uMode > 1.5 && uMode < 2.5) c = float4(n * 0.5 + 0.5, 1.0);\n"
    "    vColor = c;\n    vTex = aTexCoord;\n" WR_VS_POS
    "}\n";

// Lit and vertex-colour programs read no normal: the normals view uses the fake-lit programs
// (task 12c: dropping the normal fetch and normalize from the 300k-triangle highway view).
#define WR_VS_LIT_IN "    float3 aPosition,\n    float2 aTexCoord,\n    uniform float4x4 uMVP,\n    uniform float4 uColor,\n/*FOGIN*/"
const char* kVsLit =
    "void main(\n" WR_VS_LIT_IN "    float2 aLightmap,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float2 out vLm : TEXCOORD1/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vLm = aLightmap;\n" WR_VS_POS
    "}\n";

// Task 12c: props with baked per-vertex lighting (Draw::lightmap == kVertexColor). The colour
// is the 4 bytes of Vertex::lm read as normalised RGBA on attribute 4 (stored at half
// brightness, so x2); the fragment programs are the fake-lit ones (texture x vColor).
const char* kVsVcol =
    "void main(\n" WR_VS_LIT_IN "    float4 aColor,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0/*FOGOUT*/)\n"
    "{\n"
    "    vColor = float4(uColor.rgb * aColor.rgb * 2.0, uColor.a);\n    vTex = aTexCoord;\n" WR_VS_POS
    "}\n";

const char* kVsBlendFake =
    "void main(\n" WR_VS_COMMON_IN
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float out vBlend : TEXCOORD1/*FOGOUT*/)\n"
    "{\n"
    "    float3 n = normalize(aNormal.xyz);\n"
    "    float lit = 0.45 + 0.55 * (0.5 + 0.5 * dot(n, uLight));\n"
    "    vColor = float4(uColor.rgb * lit, uColor.a);\n"
    "    vTex = aTexCoord;\n    vBlend = aNormal.w;\n" WR_VS_POS
    "}\n";

const char* kVsBlendLit =
    "void main(\n" WR_VS_LIT_IN "    float4 aNormal,\n    float2 aLightmap,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float out vBlend : TEXCOORD1,\n    float2 out vLm : TEXCOORD2/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vBlend = aNormal.w;\n    vLm = aLightmap;\n" WR_VS_POS
    "}\n";

// Task 10: fragment programs come in variants with and without `discard`. On the Vita's
// PowerVR GPU a program that can discard is treated as punch-through for every draw that uses
// it, which defeats hidden-surface removal; opaque surfaces must use a program without it.
const char* kFsFake =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
// v0.66.4 uCut: the alpha a cut-out material is drawn from ($alphatestreference, or the engine's own).
const char* kFsFakeAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex, uniform float uCut) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    if (t.a < uCut) discard;\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
// Props drawn blended by their render alpha (break pieces fading out, [SDK] SUB_PerformFadeOut;
// 0.55.12 distance and screen fades): uFade.x is the alpha. [SDK] VertexLitGeneric multiplies it
// by the base texture's alpha unless that alpha is a mask (0.55.13, MAT_ALPHA_MASK): uFade.y is 1
// to use the texture's alpha, 0 not to.
const char* kFsFakeFade =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex, uniform float2 uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, lerp(1.0, t.a, uFade.y) * uFade.x/*FOGA*/);\n}\n";
// v0.49: Infected-shader props (source/shared/infected_tint.h): the tint base's alpha is the
// luminance, its colour the skin mask; uTex2 is the palette and uTint = (skin row v, cloth row
// v, u scale, u offset). Two palette reads per pixel; only the corpse-pile props use it.
const char* kFsTint =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex, uniform sampler2D uTex2,\n"
    "            uniform float4 uTint) : COLOR\n"
    "{\n    float4 b = tex2D(uTex, vTex);\n    float u = b.a * uTint.z + uTint.w;\n"
    "    float3 s = tex2D(uTex2, float2(u, uTint.x)).rgb;\n    float3 c = tex2D(uTex2, float2(u, uTint.y)).rgb;\n"
    "    return float4(lerp(c, s, b.g) * vColor.rgb/*FOGADD*/, 1.0/*FOGA*/);\n}\n";
const char* kFsLit =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n"
    "    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsLitAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap, uniform float uCut) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    if (t.a < uCut) discard;\n    float4 l = tex2D(uLightmap, vLm);\n"
    "    float3 lit = l.rgb * 2.0;\n    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendFake =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendFakeAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2, uniform float uCut) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    if (t.a < uCut) discard;\n    return float4(t.rgb * vColor.rgb/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendLit =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1, float2 vLm : TEXCOORD2/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2, uniform sampler2D uLightmap) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";
const char* kFsBlendLitAlpha =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1, float2 vLm : TEXCOORD2/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uTex2, uniform sampler2D uLightmap, uniform float uCut) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n"
    "    if (t.a < uCut) discard;\n    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n"
    "    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, t.a/*FOGA*/);\n}\n";

// v0.49: lightmapped surfaces with a cube map reflection (maps/<name>.venv). [SDK]
// LightmappedGeneric adds envmap * $envmaptint * mask * fresnel to the lit base, after
// $envmapcontrast (lerp towards the squared colour) and $envmapsaturation (lerp from its
// luminance); fresnel = f + (1 - f) * (1 - N.V)^5 with f = $fresnelreflection (default 1: none).
// The reflection vector is reflect(position - eye, normal) unnormalised, which is linear in the
// position and so exact across a flat face; the fresnel term is per vertex.
const char* kVsLitEnv =
    "void main(\n" WR_VS_LIT_IN "    float4 aNormal,\n    float2 aLightmap,\n    uniform float3 uEye,\n    uniform float4 uEnvParams,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float2 out vLm : TEXCOORD1,\n    float4 out vRefl : TEXCOORD2/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vLm = aLightmap;\n"
    "    float3 n = normalize(aNormal.xyz);\n    float3 e = aPosition - uEye;\n"
    "    float fr = 1.0 - saturate(dot(n, -normalize(e)));\n    fr = fr * fr * fr * fr * fr;\n"
    "    vRefl = float4(reflect(e, n), uEnvParams.w + (1.0 - uEnvParams.w) * fr);\n" WR_VS_POS
    "}\n";
#define WR_FS_ENV_IN \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1, float4 vRefl : TEXCOORD2/*FOGIN*/,\n" \
    "            uniform sampler2D uTex, uniform sampler2D uLightmap, uniform samplerCUBE uEnv, uniform sampler2D uEnvMask,\n" \
    "            uniform float4 uEnvTint, uniform float4 uEnvParams, uniform float uCut) : COLOR\n"
#define WR_FS_ENV_REFL \
    "    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n" \
    "    float3 s = texCUBE(uEnv, vRefl.xyz).rgb;\n    s = lerp(s, s * s, uEnvParams.y);\n" \
    "    float g = dot(s, float3(0.3, 0.59, 0.11));\n    s = lerp(float3(g, g, g), s, uEnvParams.z);\n" \
    "    float4 mk = tex2D(uEnvMask, vTex);\n    float3 mm = lerp(mk.rgb, mk.aaa, uEnvTint.w);\n" \
    "    s = s * uEnvTint.rgb * mm * (lerp(1.0, 1.0 - t.a, uEnvParams.x) * vRefl.w);\n"
#define WR_FS_ENV_BODY WR_FS_ENV_REFL \
    "    return float4((t.rgb * vColor.rgb * lit + s * vColor.rgb)/*FOGADD*/, t.a/*FOGA*/);\n}\n"
const char* kFsLitEnv = WR_FS_ENV_IN "{\n    float4 t = tex2D(uTex, vTex);\n" WR_FS_ENV_BODY;
const char* kFsLitEnvAlpha = WR_FS_ENV_IN "{\n    float4 t = tex2D(uTex, vTex);\n    if (t.a < uCut) discard;\n" WR_FS_ENV_BODY;

// v0.62.8 brush models an areaportal window draws faded ([SDK] C_FuncAreaPortalWindow sets the
// render blend): the lit program with its alpha times uFade.x; uFade.y is 1 for a translucent
// material (its texture alpha counts), 0 for an opaque one (only the blend).
const char* kFsLitFade =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap, uniform float2 uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 l = tex2D(uLightmap, vLm);\n    float3 lit = l.rgb * 2.0;\n"
    "    return float4(t.rgb * vColor.rgb * lit/*FOGADD*/, lerp(1.0, t.a, uFade.y) * uFade.x/*FOGA*/);\n}\n";
// v0.62.8 [SDK] WindowImposter (windowimposter_vs20.fxc, windowimposter_ps2x.fxc): the cube map
// sampled along the world-space vector from the eye to the vertex, times the modulation colour
// (uColor), with alpha 1 times the modulation alpha (uFade.x: the window's blend, else 1).
const char* kVsWindow =
    "void main(\n    float3 aPosition,\n    uniform float4x4 uMVP,\n    uniform float4 uColor,\n    uniform float3 uEye,\n/*FOGIN*/"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float3 out vEye : TEXCOORD0/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vEye = aPosition - uEye;\n" WR_VS_POS
    "}\n";
const char* kFsWindow =
    "float4 main(float4 vColor : COLOR, float3 vEye : TEXCOORD0/*FOGIN*/, uniform samplerCUBE uEnv, uniform float2 uFade) : COLOR\n"
    "{\n    float3 s = texCUBE(uEnv, vEye).rgb;\n    return float4(s * vColor.rgb/*FOGADD*/, uFade.x/*FOGA*/);\n}\n";

// v0.66.4 what a material's own keys do beyond picture x light (maps/<name>.vlamp, vlampfmt::Look). [SDK]
// UnlitGeneric: picture x colour, and like everything the exposure; the picture may slide (uUv: scale, offset).
const char* kVsUnlit =
    "void main(\n" WR_VS_LIT_IN "    uniform float4 uUv,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord * uUv.xy + uUv.zw;\n" WR_VS_POS
    "}\n";
// UnlitTwoTexture: the product of two pictures, of which the second stays where it is.
const char* kVsUnlitTwo =
    "void main(\n" WR_VS_LIT_IN "    uniform float4 uUv,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n    float2 out vTex2 : TEXCOORD1/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord * uUv.xy + uUv.zw;\n    vTex2 = aTexCoord;\n" WR_VS_POS
    "}\n";
const char* kFsUnlitTwo =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1/*FOGIN*/, uniform sampler2D uTex, uniform sampler2D uTex2,\n"
    "            uniform float2 uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex2);\n"
    "    return float4(t.rgb * t2.rgb * vColor.rgb/*FOGADD*/, t.a * t2.a * uFade.x/*FOGA*/);\n}\n";
// A light of its own ($selfillum): by the picture's alpha the surface shows uGlow instead of the light that falls on
// it, reckoned in linear light. [Bin] stdshader 0x1001dd88: on lightmapped surfaces the material's colour counts for both.
const char* kFsSelfLit =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1/*FOGIN*/,\n"
    "            uniform sampler2D uTex, uniform sampler2D uLightmap, uniform float4 uGlow) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 l = tex2D(uLightmap, vLm);\n    float3 own = uGlow.rgb;\n"
    "    float3 lit = pow(max(l.rgb * 2.0, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2));\n    lit = lerp(lit, own, t.a);\n"
    "    return float4(t.rgb * pow(lit, float3(0.4545455, 0.4545455, 0.4545455)) * vColor.rgb/*FOGADD*/, 1.0/*FOGA*/);\n}\n";
// 0x1003eb95: on models the colour (uColor.rgb) counts for the light that falls on it alone. uGlow.w: 1 when uTex2's
// colour is the mask ($selfillummask), 0 for the picture's alpha. uColor.a is the scene's brightness.
const char* kVsSelfVcol =
    "void main(\n" WR_VS_LIT_IN "    uniform float4 uUv,\n    float4 aColor,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n    float3 out vLin : TEXCOORD1/*FOGOUT*/)\n"
    "{\n"
    "    vLin = pow(max(aColor.rgb * 2.0 * uColor.rgb, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2));\n"
    "    vColor = float4(uColor.a, uColor.a, uColor.a, 1.0);\n    vTex = aTexCoord * uUv.xy + uUv.zw;\n" WR_VS_POS
    "}\n";
const char* kFsSelfVcol =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vLin : TEXCOORD1/*FOGIN*/, uniform sampler2D uTex, uniform sampler2D uTex2,\n"
    "            uniform float4 uGlow, uniform float2 uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 g = tex2D(uTex2, vTex);\n    float3 ta = t.aaa;\n    float3 gm = g.rgb;\n"
    "    float3 m = lerp(ta, gm, uGlow.w);\n    float3 own = uGlow.rgb;\n    float3 lit = lerp(vLin, own, m);\n"
    "    return float4(t.rgb * pow(lit, float3(0.4545455, 0.4545455, 0.4545455)) * vColor.rgb/*FOGADD*/, uFade.x/*FOGA*/);\n}\n";
// $blendtintbybasealpha: the colour (the material's and the prop's) counts by the picture's alpha, so that a
// painted car keeps its chrome and rust. uPaint.rgb: the colour in linear light, less 1.
const char* kFsPaint =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0/*FOGIN*/, uniform sampler2D uTex, uniform float4 uPaint, uniform float2 uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n"
    "    float3 p = pow(max(1.0 + uPaint.rgb * t.a, float3(0.0001, 0.0001, 0.0001)), float3(0.4545455, 0.4545455, 0.4545455));\n"
    "    return float4(t.rgb * p * vColor.rgb/*FOGADD*/, uFade.x/*FOGA*/);\n}\n";
// A vertex-lit picture that slides (a conveyor belt).
const char* kVsVcolMove =
    "void main(\n" WR_VS_LIT_IN "    uniform float4 uUv,\n    float4 aColor,\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0/*FOGOUT*/)\n"
    "{\n"
    "    vColor = float4(uColor.rgb * aColor.rgb * 2.0, uColor.a);\n    vTex = aTexCoord * uUv.xy + uUv.zw;\n" WR_VS_POS
    "}\n";

// v0.64.0 the flashlight in the surface's own pass. Until 0.63 it was a second, added pass
// (kVsFlash/kFsFlash below, the engine's way: [SDK] DrawFlashlight_dx90 draws it as its own
// additive pass): every lit surface in the light's frustum drawn twice, 13.5-15.8 ms of GPU time
// on PS Vita 1000 (0.63.4 GPU breakdown). These programs add the same term in the surface's own
// pass: base + albedo x cookie x saturate(N.L) x attenuation x fade x scale x (1 - fog), which is
// what the added pass put on top of the base (the base is then not rounded to 8 bits before the
// add, so a channel can differ by 1 of 255). The numbers are kFsFlash's: the cookie's (0.5, -0.5)
// scale and 0.5 offset are folded into uFlashTex (so the cookie is a projected read, xy / w), 1/d
// comes from one rsqrt, and the fade from 0.6 x far to far is 2.5 - d / (0.4 x far) with
// uFlashFar = 1 / (0.4 x far). vColor.a is the fog amount (these programs always carry the fog
// code; with fog off its density is 0). The albedo is the base texture's; v0.64.1 for two-layer
// blends both layers blended, as the surface's own ([SDK] flashlight_ps2x.fxc WORLDVERTEXTRANSITION:
// lerp(base2, base1, 1 - the vertex's blend), colour only).
#define WR_VS_FLASH_UNI "    uniform float4x4 uModel,\n    uniform float4x4 uFlashTex,\n    uniform float3 uFlashPos,\n"
#define WR_VS_FLASH                                                \
    "    float4 wp = mul(float4(aPosition, 1.0), uModel);\n"       \
    "    vProj = mul(wp, uFlashTex).xyw;\n"                        \
    "    vLight = uFlashPos - wp.xyz;\n"                           \
    "    vNormal = mul(float4(aNormal.xyz, 0.0), uModel).xyz;\n"
// v0.66.4 the cookie (effects/flashlight001, [Data] grey) by its red alone; uFlashTone is the light's scale times
// the material's and prop's own colour, which vColor holds for the surface's own light.
#define WR_FS_FLASH_UNI "            uniform sampler2D uCookie, uniform float4 uAtten, uniform float uFlashFar, uniform float4 uFlashTone, uniform float uCut"
// /*FLCOOKIE*/ is the projected read, or (if that does not compile) the divide as kFsFlash.
// v1.0.6 The light is worked out only where some of it arrives: where its picture is not black, in front of it and
// nearer than its reach (uAtten.w: that squared; at it the fade is 0). Everywhere else the term was 0 as well, after
// 26 of the 35 instructions, and these programs draw whole chunks and props of which the cone covers a part. The
// picture is read outside the condition: a read in there would wait for it. The constant and the quadratic term of the
// attenuation are 0 (render::Flashlight), so they are left out.
#define WR_FL_WHERE "    float ck = /*FLCOOKIE*/.r;\n    float dd = dot(vLight, vLight);\n    if (ck > 0.0 && vProj.z > 0.0 && dd < uAtten.w) {\n"
#define WR_FL_AT                                                                                             \
    "        float rd = rsqrt(dd);\n"                                                                      \
    "        float nl = saturate(dot(vNormal, vLight) * rsqrt(dot(vNormal, vNormal)) * rd);\n"             \
    "        float at = saturate(uAtten.y * rd) * saturate(2.5 - dd * rd * uFlashFar);\n"
#define WR_FS_FLASH_TERM WR_FL_WHERE WR_FL_AT "        light = light + uFlashTone.rgb * (ck * nl * at * (1.0 - vColor.a));\n    }\n"
static_assert(Flashlight::kConstant == 0.f && Flashlight::kQuadratic == 0.f, "the programs leave these terms out");
// v0.66.0 the light on a held or hanging survivor (render/flashlight.h `cinematic`): the same light
// in the surface's own pass, but added in linear light, where the game adds it: the surface's own
// light (vColor x lit, a display value) and the light's (its cookie, too, read as a display value)
// go to linear with the power 2.2 and the sum comes back with 1 / 2.2. The cookie
// (effects/spotlight) is grey, so its red is all of it. The fog's 1 - f that vColor.rgb carries
// goes with the cookie.
#define WR_FS_CINE_UNI WR_FS_FLASH_UNI ", uniform float4 uFlashColor"
#define WR_FS_CINE_TERM                                                                                      \
    WR_FL_WHERE WR_FL_AT                                                                                     \
    "        ck = pow(max(ck * (1.0 - vColor.a), 0.0001), 2.2);\n"                                         \
    "        light = pow(max(light, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) + uFlashColor.rgb * (nl * at * ck);\n" \
    "        light = pow(light, float3(0.4545455, 0.4545455, 0.4545455));\n    }\n"
#define WR_DISCARD "    if (t.a < uCut) discard;\n"
const char* kVsFlLit =
    "void main(\n" WR_VS_LIT_IN "    float2 aLightmap,\n    float4 aNormal,\n" WR_VS_FLASH_UNI
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float2 out vLm : TEXCOORD1,\n    float3 out vProj : TEXCOORD2,\n    float3 out vLight : TEXCOORD3,\n"
    "    float3 out vNormal : TEXCOORD4/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vLm = aLightmap;\n" WR_VS_FLASH WR_VS_POS
    "}\n";
#define WR_FS_FLLIT(cut, uni, term)                                                                                   \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1, float3 vProj : TEXCOORD2,\n" \
    "            float3 vLight : TEXCOORD3, float3 vNormal : TEXCOORD4/*FOGIN*/, uniform sampler2D uTex, uniform sampler2D uLightmap,\n" \
    uni ") : COLOR\n"                                                                                                \
    "{\n    float4 t = tex2D(uTex, vTex);\n" cut "    float4 l = tex2D(uLightmap, vLm);\n    float3 light = vColor.rgb * (l.rgb * 2.0);\n" term \
    "    return float4(t.rgb * light/*FOGADD*/, t.a/*FOGA*/);\n}\n"
const char* kFsFlLit = WR_FS_FLLIT("", WR_FS_FLASH_UNI, WR_FS_FLASH_TERM);
const char* kFsCiLit[2] = {WR_FS_FLLIT("", WR_FS_CINE_UNI, WR_FS_CINE_TERM),
                           WR_FS_FLLIT(WR_DISCARD, WR_FS_CINE_UNI, WR_FS_CINE_TERM)};
const char* kVsFlLitBlend =
    "void main(\n" WR_VS_LIT_IN "    float4 aNormal,\n    float2 aLightmap,\n" WR_VS_FLASH_UNI
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float out vBlend : TEXCOORD1,\n    float2 out vLm : TEXCOORD2,\n    float3 out vProj : TEXCOORD3,\n"
    "    float3 out vLight : TEXCOORD4,\n    float3 out vNormal : TEXCOORD5/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vBlend = aNormal.w;\n    vLm = aLightmap;\n" WR_VS_FLASH WR_VS_POS
    "}\n";
#define WR_FS_FLBLEND(cut, uni, term)                                                                                 \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float vBlend : TEXCOORD1, float2 vLm : TEXCOORD2,\n" \
    "            float3 vProj : TEXCOORD3, float3 vLight : TEXCOORD4, float3 vNormal : TEXCOORD5/*FOGIN*/,\n"          \
    "            uniform sampler2D uTex, uniform sampler2D uTex2, uniform sampler2D uLightmap,\n" uni ") : COLOR\n"   \
    "{\n    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend));\n" cut \
    "    float4 l = tex2D(uLightmap, vLm);\n    float3 light = vColor.rgb * (l.rgb * 2.0);\n" term                      \
    "    return float4(t.rgb * light/*FOGADD*/, t.a/*FOGA*/);\n}\n"
const char* kFsFlLitBlend = WR_FS_FLBLEND("", WR_FS_FLASH_UNI, WR_FS_FLASH_TERM);
const char* kFsCiLitBlend[2] = {WR_FS_FLBLEND("", WR_FS_CINE_UNI, WR_FS_CINE_TERM),
                                WR_FS_FLBLEND(WR_DISCARD, WR_FS_CINE_UNI, WR_FS_CINE_TERM)};
const char* kVsFlLitEnv =
    "void main(\n" WR_VS_LIT_IN "    float4 aNormal,\n    float2 aLightmap,\n    uniform float3 uEye,\n    uniform float4 uEnvParams,\n"
    WR_VS_FLASH_UNI
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float2 out vLm : TEXCOORD1,\n    float4 out vRefl : TEXCOORD2,\n    float3 out vProj : TEXCOORD3,\n"
    "    float3 out vLight : TEXCOORD4,\n    float3 out vNormal : TEXCOORD5/*FOGOUT*/)\n"
    "{\n"
    "    vColor = uColor;\n    vTex = aTexCoord;\n    vLm = aLightmap;\n"
    "    float3 n = normalize(aNormal.xyz);\n    float3 e = aPosition - uEye;\n"
    "    float fr = 1.0 - saturate(dot(n, -normalize(e)));\n    fr = fr * fr * fr * fr * fr;\n"
    "    vRefl = float4(reflect(e, n), uEnvParams.w + (1.0 - uEnvParams.w) * fr);\n" WR_VS_FLASH WR_VS_POS
    "}\n";
#define WR_FS_FLENV(cut, uni, term)                                                                                   \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vLm : TEXCOORD1, float4 vRefl : TEXCOORD2,\n" \
    "            float3 vProj : TEXCOORD3, float3 vLight : TEXCOORD4, float3 vNormal : TEXCOORD5/*FOGIN*/,\n"          \
    "            uniform sampler2D uTex, uniform sampler2D uLightmap, uniform samplerCUBE uEnv, uniform sampler2D uEnvMask,\n" \
    "            uniform float4 uEnvTint, uniform float4 uEnvParams,\n" uni ") : COLOR\n"                              \
    "{\n    float4 t = tex2D(uTex, vTex);\n" cut WR_FS_ENV_REFL                                                       \
    "    float3 light = vColor.rgb * lit;\n" term                                                                     \
    "    return float4((t.rgb * light + s * vColor.rgb)/*FOGADD*/, t.a/*FOGA*/);\n}\n"
const char* kFsFlLitEnv = WR_FS_FLENV("", WR_FS_FLASH_UNI, WR_FS_FLASH_TERM);
const char* kFsCiLitEnv[2] = {WR_FS_FLENV("", WR_FS_CINE_UNI, WR_FS_CINE_TERM),
                              WR_FS_FLENV(WR_DISCARD, WR_FS_CINE_UNI, WR_FS_CINE_TERM)};
const char* kVsFlVcol =
    "void main(\n" WR_VS_LIT_IN "    float4 aColor,\n    float4 aNormal,\n" WR_VS_FLASH_UNI
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0,\n"
    "    float3 out vProj : TEXCOORD1,\n    float3 out vLight : TEXCOORD2,\n    float3 out vNormal : TEXCOORD3/*FOGOUT*/)\n"
    "{\n"
    "    vColor = float4(uColor.rgb * aColor.rgb * 2.0, uColor.a);\n    vTex = aTexCoord;\n" WR_VS_FLASH WR_VS_POS
    "}\n";
#define WR_FS_FLVCOL(cut, uni, term)                                                                                  \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vProj : TEXCOORD1, float3 vLight : TEXCOORD2,\n" \
    "            float3 vNormal : TEXCOORD3/*FOGIN*/, uniform sampler2D uTex,\n" uni ") : COLOR\n"                     \
    "{\n    float4 t = tex2D(uTex, vTex);\n" cut "    float3 light = vColor.rgb;\n" term                                \
    "    return float4(t.rgb * light/*FOGADD*/, t.a/*FOGA*/);\n}\n"
const char* kFsFlVcol = WR_FS_FLVCOL("", WR_FS_FLASH_UNI, WR_FS_FLASH_TERM);
const char* kFsCiVcol[2] = {WR_FS_FLVCOL("", WR_FS_CINE_UNI, WR_FS_CINE_TERM),
                            WR_FS_FLVCOL(WR_DISCARD, WR_FS_CINE_UNI, WR_FS_CINE_TERM)};
// v0.66.4 a prop painted by its picture's alpha (kFsPaint), with either light.
#define WR_PAINT "    t.rgb = t.rgb * pow(max(1.0 + uPaint.rgb * t.a, float3(0.0001, 0.0001, 0.0001)), float3(0.4545455, 0.4545455, 0.4545455));\n"
const char* kFsFlPaint = WR_FS_FLVCOL(WR_PAINT, WR_FS_FLASH_UNI ", uniform float4 uPaint", WR_FS_FLASH_TERM);
const char* kFsCiPaint = WR_FS_FLVCOL(WR_PAINT, WR_FS_CINE_UNI ", uniform float4 uPaint", WR_FS_CINE_TERM);
// The tinted props (kFsTint) in it.
const char* kFsCiTint =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vProj : TEXCOORD1, float3 vLight : TEXCOORD2,\n"
    "            float3 vNormal : TEXCOORD3/*FOGIN*/, uniform sampler2D uTex, uniform sampler2D uTex2, uniform float4 uTint,\n"
    WR_FS_CINE_UNI ") : COLOR\n"
    "{\n    float4 b = tex2D(uTex, vTex);\n    float u = b.a * uTint.z + uTint.w;\n"
    "    float3 ts = tex2D(uTex2, float2(u, uTint.x)).rgb;\n    float3 tc = tex2D(uTex2, float2(u, uTint.y)).rgb;\n"
    "    float3 tinted = lerp(tc, ts, b.g);\n    float3 light = vColor.rgb;\n" WR_FS_CINE_TERM
    "    return float4(tinted * light/*FOGADD*/, 1.0/*FOGA*/);\n}\n";
#undef WR_FS_FLLIT
#undef WR_FS_FLBLEND
#undef WR_FS_FLENV
#undef WR_FS_FLVCOL
#undef WR_PAINT
#undef WR_DISCARD
// Marker replacements: off (fog off) and on. The fog programs are only used in the textured
// view, where uColor is white, so vColor.a (otherwise uColor.a) is free to carry the fog amount
// and the fragment alpha is the texture's alone.
struct FogText {
    const char* marker;
    const char* off;
    const char* on;
};
const FogText kFogVs[] = {
    {"/*FOGIN*/", "", "    uniform float4 uFog[3],\n"},
    {"/*FOGOUT*/", "", ""},
    {"/*FOGCODE*/", "",
     "    float f = min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z);\n    vColor = float4(vColor.rgb * (1.0 - f), f);\n"},
};
const FogText kFogFs[] = {
    {"/*FOGIN*/", "", ", uniform float3 uFogColor"},
    // The rgb comes scaled by 1 - f; (1 - f)(1 + f) = 1 - f^2 (fog_math.h).
    {"/*FOGADD*/", "", " * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a)"},
    {"/*FOGA*/", " * vColor.a", ""},
};

// Copy of `src` with every marker replaced (malloc'd; caller frees). `semantic` fills %s.
char* expand_fog(const char* src, const FogText* t, int n, bool fog, const char* semantic) {
    size_t cap = strlen(src) + 1;
    for (int i = 0; i < n; ++i) cap += 4 * (strlen(t[i].on) + 16);
    char* out = static_cast<char*>(malloc(cap));
    size_t o = 0;
    for (const char* p = src; *p;) {
        int hit = -1;
        for (int i = 0; i < n; ++i)
            if (strncmp(p, t[i].marker, strlen(t[i].marker)) == 0) hit = i;
        if (hit < 0) { out[o++] = *p++; continue; }
        const char* rep = fog ? t[hit].on : t[hit].off;
        o += static_cast<size_t>(snprintf(out + o, cap - o, rep, semantic));
        p += strlen(t[hit].marker);
    }
    out[o] = 0;
    return out;
}

// Distinct colour per chunk index (golden-ratio hue walk).
void chunk_color(uint32_t i, float out[4]) {
    float h = fmodf(i * 0.61803398875f, 1.f) * 6.f;
    const float x = 1.f - fabsf(fmodf(h, 2.f) - 1.f);
    float r = 0, g = 0, b = 0;
    if (h < 1) { r = 1; g = x; } else if (h < 2) { r = x; g = 1; } else if (h < 3) { g = 1; b = x; }
    else if (h < 4) { g = x; b = 1; } else if (h < 5) { r = x; b = 1; } else { r = 1; b = x; }
    out[0] = 0.25f + 0.7f * r; out[1] = 0.25f + 0.7f * g; out[2] = 0.25f + 0.7f * b; out[3] = 1.f;
}

}  // namespace

const char* shade_mode_name(ShadeMode m) {
    switch (m) {
        case ShadeMode::Textured: return "TEXTURED";
        case ShadeMode::MaterialLit: return "MATERIAL";
        case ShadeMode::Normals: return "NORMALS";
        case ShadeMode::Chunks: return "CHUNKS";
        default: return "?";
    }
}

// Glow outline: position only, one colour.
static const char kVsGlow[] =
    "void main(float3 aPosition, uniform float4x4 uMVP, float4 out vPos : POSITION) {\n"
    "    vPos = mul(float4(aPosition, 1.0), uMVP);\n}\n";
static const char kFsGlow[] = "float4 main(uniform float4 uColor) : COLOR {\n    return uColor;\n}\n";

// v0.51.1 the flashlight's additive pass (render/flashlight.h, [SDK] DoFlashlight): the base
// texture times the cookie projected from the light, saturate(c + l/d + q/d^2), saturate(N.L),
// the fade from 0.6 x far to far and the colour scale (uAtten.w), fogged to black; drawn over
// the opaque and alpha-tested world and props with GL_ONE, GL_ONE. v0.51.2: props light by
// their own normals (vmap v12).
static const char kVsFlash[] =
    "void main(\n"
    "    float3 aPosition,\n    float2 aTexCoord,\n    float4 aNormal,\n"
    "    uniform float4x4 uMVP,\n    uniform float4x4 uModel,\n    uniform float4x4 uFlashVP,\n    uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION,\n    float2 out vTex : TEXCOORD0,\n    float4 out vProj : TEXCOORD1,\n"
    "    float3 out vWorld : TEXCOORD2,\n    float4 out vNormal : TEXCOORD3,\n    float out vBlend : TEXCOORD4,\n    uniform float4 uUv)\n"
    "{\n"
    "    vBlend = aNormal.w;\n"
    "    float4 wp = mul(float4(aPosition, 1.0), uModel);\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uMVP);\n"
    "    vProj = mul(wp, uFlashVP);\n"
    "    vWorld = wp.xyz;\n"
    "    vNormal.xyz = mul(float4(aNormal.xyz, 0.0), uModel).xyz;\n"
    "    vNormal.w = min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z);\n"
    "    vTex = aTexCoord * uUv.xy + uUv.zw;\n"
    "}\n";
// v0.64.1 a two-layer blend's albedo is both layers blended as its own pass blends them (uBlend2
// 1; 0 for every other surface, which keeps the first layer).
#define WR_FS_FLASH(alpha)                                                                                           \
    "float4 main(float2 vTex : TEXCOORD0, float4 vProj : TEXCOORD1, float3 vWorld : TEXCOORD2, float4 vNormal : TEXCOORD3,\n" \
    "            float vBlend : TEXCOORD4, uniform sampler2D uTex, uniform sampler2D uTex2, uniform sampler2D uCookie,\n"       \
    "            uniform float4 uFlashPos, uniform float4 uAtten, uniform float uBlend2, uniform float4 uTone, uniform float uCut) : COLOR\n" \
    "{\n"                                                                                                            \
    /* through locals: two half4 reads and a float weight are an ambiguous lerp to the Vita's compiler */         \
    "    float4 t = tex2D(uTex, vTex);\n    float4 t2 = tex2D(uTex2, vTex);\n    t = lerp(t, t2, saturate(vBlend) * uBlend2);\n" alpha \
    "    float3 l = uFlashPos.xyz - vWorld;\n"                                                                      \
    "    float d = length(l);\n"                                                                                    \
    "    l = l / d;\n"                                                                                              \
    "    float nl = saturate(dot(normalize(vNormal.xyz), l));\n"                                                    \
    "    float a = saturate(uAtten.x + uAtten.y / d + uAtten.z / (d * d)) * saturate((uFlashPos.w - d) / (0.4 * uFlashPos.w));\n" \
    "    float inside = step(0.0, vProj.w);\n"                                                                      \
    "    float3 c = tex2D(uCookie, float2(0.5, -0.5) * (vProj.xy / max(vProj.w, 0.001)) + 0.5).rgb * inside;\n"                  \
    "    return float4(al * c * (nl * a * uAtten.w * (1.0 - vNormal.w * vNormal.w)), 1.0);\n"                                 \
    "}\n"
// v0.66.4 the material's and prop's colour (uTone), or painted by the picture's alpha (uTone: as uPaint).
#define WR_TONE "    float3 al = t.rgb * uTone.rgb;\n"
static const char kFsFlash[] = WR_FS_FLASH(WR_TONE);
static const char kFsFlashAlpha[] = WR_FS_FLASH("    if (t.a < uCut) discard;\n" WR_TONE);
static const char kFsFlashPaint[] =
    WR_FS_FLASH("    float3 al = t.rgb * pow(max(1.0 + uTone.rgb * t.a, float3(0.0001, 0.0001, 0.0001)), float3(0.4545455, 0.4545455, 0.4545455));\n");
#undef WR_TONE
#undef WR_FS_FLASH

bool WorldRenderer::link(const char* vs_src, const char* fs_src, const char* name, Program& p) {
    char vname[48], fname[48];
    snprintf(vname, sizeof vname, "%s vertex", name);
    snprintf(fname, sizeof fname, "%s fragment", name);
    const GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, vs_src, vname);
    const GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, fs_src, fname);
    if (!vs || !fs) return false;
    p.id = glCreateProgram();
    glAttachShader(p.id, vs);
    glAttachShader(p.id, fs);
    glBindAttribLocation(p.id, 0, "aPosition");
    glBindAttribLocation(p.id, 1, "aTexCoord");
    glBindAttribLocation(p.id, 2, "aNormal");
    glBindAttribLocation(p.id, 3, "aLightmap");
    glBindAttribLocation(p.id, 4, "aColor");
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("%s program link failed", name);
        return false;
    }
    p.mvp = glGetUniformLocation(p.id, "uMVP");
    p.color = glGetUniformLocation(p.id, "uColor");
    p.mode = glGetUniformLocation(p.id, "uMode");
    p.light = glGetUniformLocation(p.id, "uLight");
    p.tex = glGetUniformLocation(p.id, "uTex");
    p.tex2 = glGetUniformLocation(p.id, "uTex2");
    p.lightmap = glGetUniformLocation(p.id, "uLightmap");

    p.fog = glGetUniformLocation(p.id, "uFog");
    p.fog_color = glGetUniformLocation(p.id, "uFogColor");
    p.fade = glGetUniformLocation(p.id, "uFade");
    p.tint = glGetUniformLocation(p.id, "uTint");
    p.env = glGetUniformLocation(p.id, "uEnv");
    p.env_tint = glGetUniformLocation(p.id, "uEnvTint");
    p.env_params = glGetUniformLocation(p.id, "uEnvParams");
    p.eye = glGetUniformLocation(p.id, "uEye");
    p.env_mask = glGetUniformLocation(p.id, "uEnvMask");
    p.cut = glGetUniformLocation(p.id, "uCut");
    p.uv = glGetUniformLocation(p.id, "uUv");
    p.glow = glGetUniformLocation(p.id, "uGlow");
    p.paint = glGetUniformLocation(p.id, "uPaint");
    p.flash_tone = glGetUniformLocation(p.id, "uFlashTone");
    LOGI("%s program ready (mvp %s, tex %s, tex2 %s, lightmap %s)", name, p.mvp != -1 ? "ok" : "MISSING", p.tex != -1 ? "ok" : "MISSING",
         p.tex2 != -1 ? "ok" : "-", p.lightmap != -1 ? "ok" : "-");
    return p.mvp != -1 && p.tex != -1;
}

bool WorldRenderer::init() {
    struct Def { const char* vs; const char* fs; const char* name; int index; };
    const Def defs[] = {
        {kVsFake, kFsFake, "base", kBase},
        {kVsFake, kFsFakeAlpha, "base alphatest", kBaseAlpha},
        {kVsBlendFake, kFsBlendFake, "blend", kBlend},
        {kVsBlendFake, kFsBlendFakeAlpha, "blend alphatest", kBlendAlpha},
        {kVsLit, kFsLit, "lit base", kLitBase},
        {kVsLit, kFsLitAlpha, "lit base alphatest", kLitBaseAlpha},
        {kVsBlendLit, kFsBlendLit, "lit blend", kLitBlend},
        {kVsBlendLit, kFsBlendLitAlpha, "lit blend alphatest", kLitBlendAlpha},
        {kVsVcol, kFsFake, "vertex-lit", kVcolBase},
        {kVsVcol, kFsFakeAlpha, "vertex-lit alphatest", kVcolBaseAlpha},
        {kVsVcol, kFsFakeFade, "vertex-lit fade", kVcolFade},
        {kVsVcol, kFsTint, "vertex-lit tint", kVcolTint},
        {kVsLitEnv, kFsLitEnv, "lit reflect", kLitEnv},
        {kVsLitEnv, kFsLitEnvAlpha, "lit reflect alphatest", kLitEnvAlpha},
        {kVsFake, kFsFakeFade, "base fade", kBaseFade},
        {kVsLit, kFsLitFade, "lit fade", kLitFade},
        {kVsWindow, kFsWindow, "window imposter", kWindow},
        {kVsUnlit, kFsFake, "unlit", kUnlit},
        {kVsUnlit, kFsFakeAlpha, "unlit alphatest", kUnlitAlpha},
        {kVsUnlit, kFsFakeFade, "unlit fade", kUnlitFade},
        {kVsUnlitTwo, kFsUnlitTwo, "unlit two pictures", kUnlitTwo},
        {kVsLit, kFsSelfLit, "self-lit", kSelfLit},
        {kVsSelfVcol, kFsSelfVcol, "vertex-lit self-lit", kSelfVcol},
        {kVsVcol, kFsPaint, "vertex-lit painted", kPaintVcol},
        {kVsVcolMove, kFsFake, "vertex-lit sliding", kMoveVcol},
    };
    auto link_set = [&](bool fog, const char* semantic) {
        for (const Def& d : defs) {
            char* vs = expand_fog(d.vs, kFogVs, 3, fog, semantic);
            char* fs = expand_fog(d.fs, kFogFs, 3, fog, semantic);
            char name[48];
            snprintf(name, sizeof name, "%s%s", d.name, fog ? " +fog" : "");
            bool ok = link(vs, fs, name, prog_[fog ? 1 : 0][d.index]);
            free(vs);
            free(fs);
            if (d.index == kWindow) {
                // v0.62.8: optional (it has no base texture, so link() calls it incomplete);
                // without it window imposters draw as their flat colour.
                Program& w = prog_[fog ? 1 : 0][d.index];
                if (!w.id || w.mvp == -1 || w.env == -1 || w.eye == -1 || w.fade == -1) {
                    LOGI("%s: unavailable", name);
                    w = Program();
                }
                continue;
            }
            if (d.index >= kUnlit) {  // v0.66.4 optional: without one those surfaces draw as they did before
                const Program& w = prog_[fog ? 1 : 0][d.index];
                const bool whole = ok && (!fog || (w.fog != -1 && w.fog_color != -1)) && (d.index != kUnlitTwo || w.tex2 != -1) &&
                                   ((d.index != kSelfLit && d.index != kSelfVcol) || w.glow != -1) && (d.index != kPaintVcol || w.paint != -1);
                if (!whole) {
                    LOGI("%s: unavailable", name);
                    prog_[fog ? 1 : 0][d.index] = Program();
                }
                continue;
            }
            if ((d.index == kLitEnv || d.index == kLitEnvAlpha) && (!ok || prog_[fog ? 1 : 0][d.index].env == -1)) {
                // v0.49: optional; without them reflecting surfaces draw as plain lit ones.
                LOGI("%s: unavailable", name);
                prog_[fog ? 1 : 0][d.index] = Program();
                continue;
            }
            if (d.index == kVcolTint && (!ok || prog_[fog ? 1 : 0][d.index].tint == -1)) {
                // v0.49: optional; without it the tinted props draw their grey base.
                LOGI("%s: unavailable", name);
                prog_[fog ? 1 : 0][d.index] = Program();
                continue;
            }
            if (!ok || (fog && (prog_[1][d.index].fog == -1 || prog_[1][d.index].fog_color == -1))) return false;
        }
        return true;
    };
    if (!link_set(false, "") || prog_[0][kLitBase].lightmap == -1) return false;
    link(kVsGlow, kFsGlow, "glow", glow_);  // no texture, so link() reports it as incomplete
    if (glow_.mvp == -1 || glow_.color == -1) glow_.id = 0;
    LOGI("glow program: %s", glow_.id ? "ready" : "unavailable (no outlines)");
    have_fog_ = link_set(true, "");
    have_env_ = prog_[0][kLitEnv].id && prog_[0][kLitEnvAlpha].id;  // (the fog set is checked per draw)
    LOGI("reflection programs: %s", have_env_ ? "ready" : "unavailable (no reflections)");
    LOGI("fog programs: %s", have_fog_ ? "ready" : "unavailable (fog off)");
    // v0.51.1 the flashlight programs (optional: without them the world is not lit by it).
    for (int k = 0; k < 3; ++k) {
        Program& f = flashp_[k];
        if (!link(kVsFlash, k == 2 ? kFsFlashPaint : k ? kFsFlashAlpha : kFsFlash, k == 2 ? "flashlight painted" : k ? "flashlight alphatest" : "flashlight", f)) f = Program();
        if (!f.id) continue;
        f.model = glGetUniformLocation(f.id, "uModel");
        f.flash_vp = glGetUniformLocation(f.id, "uFlashVP");
        f.flash_pos = glGetUniformLocation(f.id, "uFlashPos");
        f.atten = glGetUniformLocation(f.id, "uAtten");
        f.cookie = glGetUniformLocation(f.id, "uCookie");
        f.blend2 = glGetUniformLocation(f.id, "uBlend2");
        f.flash_tone = glGetUniformLocation(f.id, "uTone");
        if (f.model == -1 || f.flash_vp == -1 || f.flash_pos == -1 || f.cookie == -1 || f.blend2 == -1 || f.tex2 == -1) f = Program();
    }
    LOGI("flashlight programs: %s", flashp_[0].id && flashp_[1].id ? "ready" : "unavailable (no flashlight on the world)");
    // v0.64.0 the same-pass flashlight programs (kFsFlLit), linked once with the fog code and
    // shared by both sets. Optional: a surface without its program takes the added pass, so they
    // need the added pass's programs too. The cookie is a projected read; if that does not
    // compile, the divide kFsFlash makes.
    have_flash_merge_ = false;
    if (have_fog_ && flashp_[0].id && flashp_[1].id) {
        static const FogText kCookie[] = {
            {"/*FLCOOKIE*/", "tex2D(uCookie, vProj.xy / max(vProj.z, 0.001))", "tex2Dproj(uCookie, vProj)"},
        };
        struct FlDef { const char* vs; const char* fs; const char* name; int index; };
        const FlDef fl_defs[] = {
            {kVsFlLit, kFsFlLit, "lit base +flashlight", kFlLit},
            {kVsFlLitBlend, kFsFlLitBlend, "lit blend +flashlight", kFlLitBlend},
            {kVsFlLitEnv, kFsFlLitEnv, "lit reflect +flashlight", kFlLitEnv},
            {kVsFlVcol, kFsFlVcol, "vertex-lit +flashlight", kFlVcol},
            {kVsFlVcol, kFsFlPaint, "vertex-lit painted +flashlight", kFlPaint},
            // v0.66.0 the light on a held survivor.
            {kVsFlLit, kFsCiLit[0], "lit base +red light", kCiLit},
            {kVsFlLit, kFsCiLit[1], "lit base alphatest +red light", kCiLitAlpha},
            {kVsFlLitBlend, kFsCiLitBlend[0], "lit blend +red light", kCiLitBlend},
            {kVsFlLitBlend, kFsCiLitBlend[1], "lit blend alphatest +red light", kCiLitBlendAlpha},
            {kVsFlLitEnv, kFsCiLitEnv[0], "lit reflect +red light", kCiLitEnv},
            {kVsFlLitEnv, kFsCiLitEnv[1], "lit reflect alphatest +red light", kCiLitEnvAlpha},
            {kVsFlVcol, kFsCiVcol[0], "vertex-lit +red light", kCiVcol},
            {kVsFlVcol, kFsCiVcol[1], "vertex-lit alphatest +red light", kCiVcolAlpha},
            {kVsFlVcol, kFsCiTint, "vertex-lit tint +red light", kCiTint},
            {kVsFlVcol, kFsCiPaint, "vertex-lit painted +red light", kCiPaint},
        };
        have_cine_ = true;
        for (const FlDef& d : fl_defs) {
            Program p;
            const bool cine = d.index >= kCiLit;
            const bool is_env = d.index == kFlLitEnv || d.index == kCiLitEnv || d.index == kCiLitEnvAlpha;
            const bool is_paint = d.index == kFlPaint || d.index == kCiPaint;
            const bool is_vcol = d.index == kFlVcol || d.index == kCiVcol || d.index == kCiVcolAlpha || d.index == kCiTint || is_paint;
            const bool is_two = d.index == kFlLitBlend || d.index == kCiLitBlend || d.index == kCiLitBlendAlpha || d.index == kCiTint;
            if (is_env && !have_env_) {  // reflecting surfaces draw as plain lit ones then
                prog_[0][d.index] = prog_[1][d.index] = p;
                continue;
            }
            char* vs = expand_fog(d.vs, kFogVs, 3, true, "");
            char* fs_fog = expand_fog(d.fs, kFogFs, 3, true, "");
            bool ok = false;
            for (int projected = 1; projected >= 0 && !ok; --projected) {
                char* fs = expand_fog(fs_fog, kCookie, 1, projected != 0, "");
                char name[64];
                snprintf(name, sizeof name, "%s%s", d.name, projected ? "" : " (cookie divided)");
                ok = link(vs, fs, name, p);
                free(fs);
                if (!ok && p.id) {
                    glDeleteProgram(p.id);
                    p = Program();
                }
            }
            free(vs);
            free(fs_fog);
            if (ok) {
                p.model = glGetUniformLocation(p.id, "uModel");
                p.flash_vp = glGetUniformLocation(p.id, "uFlashTex");
                p.flash_pos = glGetUniformLocation(p.id, "uFlashPos");
                p.atten = glGetUniformLocation(p.id, "uAtten");
                p.cookie = glGetUniformLocation(p.id, "uCookie");
                p.flash_far = glGetUniformLocation(p.id, "uFlashFar");
                p.flash_rgb = glGetUniformLocation(p.id, "uFlashColor");
                ok = p.model != -1 && p.flash_vp != -1 && p.flash_pos != -1 && p.atten != -1 && p.cookie != -1 && p.flash_far != -1 &&
                     p.fog != -1 && p.fog_color != -1 && (is_vcol || p.lightmap != -1) && (!is_two || p.tex2 != -1) &&
                     (!is_env || (p.env != -1 && p.env_mask != -1 && p.env_tint != -1 && p.env_params != -1 && p.eye != -1)) &&
                     (cine ? p.flash_rgb != -1 : p.flash_tone != -1) && (d.index != kCiTint || p.tint != -1) && (!is_paint || p.paint != -1);
            }
            if (!ok) {
                LOGI("%s: unavailable (%s)", d.name, cine ? "that light stays off" : "those surfaces take the flashlight's added pass");
                if (p.id) glDeleteProgram(p.id);
                p = Program();
                if (cine) have_cine_ = false;
            }
            prog_[0][d.index] = prog_[1][d.index] = p;
            if (!cine) have_flash_merge_ = have_flash_merge_ || p.id != 0;
        }
    }
    LOGI("same-pass flashlight programs: %s", have_flash_merge_ ? "ready" : "unavailable (the flashlight is an added pass)");
    LOGI("red light programs: %s", have_cine_ ? "ready" : "unavailable (no light on a held survivor)");
    return true;
}

bool WorldRenderer::load(const vmapfmt::VmapView& v, plat::FileWindow* src, const uint32_t* gpu_off) {
    unload();
    const vmapfmt::VmapHeader& h = *v.header;
    // v0.49: a GPU-only section's bytes, from the view or streamed from the file (valid until
    // the next fetch). g: 0 vertices, 1 indices, 2 prop vertices, 3 prop indices, 4 colours.
    auto fetch = [&](const void* in_view, int g, size_t byte_off, size_t bytes) -> const uint8_t* {
        if (in_view) return static_cast<const uint8_t*>(in_view) + byte_off;
        if (!bytes) return nullptr;
        if (!src || !gpu_off) return nullptr;
        return src->get(uint64_t(gpu_off[g]) + byte_off, bytes);
    };
    bool fail = false;
    fog_ = map_fog_ = h.fog;
    LOGI("fog: %s, colour %.0f %.0f %.0f, %.0f-%.0f, max density %.2f, far clip %.0f", fog_.enabled ? "on" : "off", fog_.color[0] * 255,
         fog_.color[1] * 255, fog_.color[2] * 255, fog_.start, fog_.end, fog_.max_density, fog_.far_z);
    // One vertex buffer per chunk. With a single shared VBO, each chunk's attribute pointers
    // carried a byte offset of first_vertex * 24; vitaGL stores the offset of packed VBO
    // attributes in SceGxmVertexAttribute::offset, which is 16 bits, so every chunk starting
    // past 64 KB read the wrong vertices (task 11b: props pushed the buffer to megabytes and
    // the maps rendered as exploded triangles in Vita3K and on PS Vita 1000).
    vbo_ = 1;  // marks "loaded"; the buffers live in chunks_[i].vbo
    glGenBuffers(1, &ibo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    {
        const uint16_t* ind = reinterpret_cast<const uint16_t*>(fetch(v.indices, 1, 0, h.indices.count * sizeof(uint16_t)));
        if (h.indices.count && !ind) fail = true;
        // Streamed: the parser could not check that each draw's indices stay in its chunk.
        for (uint32_t c = 0; c < h.chunks.count && ind && !v.indices && !fail; ++c) {
            const vmapfmt::Chunk& ch = v.chunks[c];
            for (uint32_t k = 0; k < ch.draw_count && !fail; ++k) {
                const vmapfmt::Draw& d = v.draws[ch.first_draw + k];
                for (uint32_t i = 0; i < d.index_count; ++i)
                    if (ind[d.first_index + i] >= ch.vertex_count) {
                        LOGI("world: index outside its chunk (draw %u)", ch.first_draw + k);
                        fail = true;
                        break;
                    }
            }
        }
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, h.indices.count * sizeof(uint16_t), fail ? nullptr : ind, GL_STATIC_DRAW);
#ifdef L4D2VITA_GUARD
        guard::clear();
        guard::watch("world indices", 0, glMapBuffer(GL_ELEMENT_ARRAY_BUFFER, GL_READ_ONLY), h.indices.count * sizeof(uint16_t));
#endif
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    chunk_count_ = h.chunks.count;
    chunks_ = static_cast<ChunkInfo*>(malloc(sizeof(ChunkInfo) * (chunk_count_ ? chunk_count_ : 1)));
    visible_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (chunk_count_ ? chunk_count_ : 1)));
    visible_dist_ = static_cast<float*>(malloc(sizeof(float) * (chunk_count_ ? chunk_count_ : 1)));
    calpha_ = static_cast<float*>(malloc(sizeof(float) * (chunk_count_ ? chunk_count_ : 1)));
    for (uint32_t c = 0; c < chunk_count_; ++c) calpha_[c] = 1.f;
    vis_lit_ = static_cast<uint8_t*>(calloc(chunk_count_ ? chunk_count_ : 1, 1));  // v0.64.0
    visible_count_ = 0;
    for (uint32_t i = 0; i < chunk_count_; ++i) {
        const vmapfmt::Chunk& c = v.chunks[i];
        memcpy(chunks_[i].mn, c.bounds_min, sizeof c.bounds_min);
        memcpy(chunks_[i].mx, c.bounds_max, sizeof c.bounds_max);
        chunks_[i].first_vertex = c.first_vertex;
        chunks_[i].first_draw = c.first_draw;
        chunks_[i].draw_count = c.draw_count;
        chunks_[i].vis = c;
        chunks_[i].model = -1;
        glGenBuffers(1, &chunks_[i].vbo);
        glBindBuffer(GL_ARRAY_BUFFER, chunks_[i].vbo);
        const uint8_t* vtx = fetch(v.vertices, 0, size_t(c.first_vertex) * sizeof(vmapfmt::Vertex), c.vertex_count * sizeof(vmapfmt::Vertex));
        if (c.vertex_count && !vtx) fail = true;
        glBufferData(GL_ARRAY_BUFFER, c.vertex_count * sizeof(vmapfmt::Vertex), vtx, GL_STATIC_DRAW);
#ifdef L4D2VITA_GUARD
        guard::watch("chunk", static_cast<int>(i), glMapBuffer(GL_ARRAY_BUFFER, GL_READ_ONLY), c.vertex_count * sizeof(vmapfmt::Vertex));
#endif
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    for (uint32_t m = 0; m < h.brush_models.count; ++m) {  // task 24: chunks of brush models
        const vmapfmt::BrushModel& bm = v.brush_models[m];
        for (uint32_t c = bm.first_chunk; c < bm.first_chunk + bm.chunk_count && c < chunk_count_; ++c) chunks_[c].model = static_cast<int32_t>(m);
    }
    draw_count_ = h.draws.count;
    draws_ = static_cast<DrawInfo*>(malloc(sizeof(DrawInfo) * (draw_count_ ? draw_count_ : 1)));
    lit_draws_ = 0;
    for (uint32_t i = 0; i < draw_count_; ++i) {
        draws_[i] = {v.draws[i].material, v.draws[i].lightmap, v.draws[i].first_index, v.draws[i].index_count};
        if (v.draws[i].lightmap != vmapfmt::kNone) ++lit_draws_;  // lightmap pages and vertex colours
    }
    material_count_ = h.materials.count;
    mats_ = static_cast<MatInfo*>(malloc(sizeof(MatInfo) * (material_count_ ? material_count_ : 1)));
    // v0.66.4 the materials' own keys and the props' paint, if the map has them (converted since then).
    const vlampfmt::View* own = g_lamp_light && g_lamp_light->ok() ? &g_lamp_light->file() : nullptr;
    exposure_ = own ? own->header->exposure : 0.f;
    any_translucent_ = false;
    uint32_t n_alpha = 0, n_trans = 0, n_blend = 0;
    for (uint32_t i = 0; i < material_count_; ++i) {
        const vmapfmt::Material& m = v.materials[i];
        for (int k = 0; k < 4; ++k) mats_[i].color[k] = m.color[k] / 255.f;
        mats_[i].texture = m.texture;
        mats_[i].texture2 = m.texture2;
        mats_[i].flags = m.flags;
        if (m.texture < h.textures.count && is_mod2x(v.str(m.name))) mats_[i].flags = vmapfmt::MAT_MOD2X | vmapfmt::MAT_TRANSLUCENT | vmapfmt::MAT_UNLIT;
        for (float& t : mats_[i].tint) t = 0;
        mats_[i].env = -1;
        plain_look(mats_[i], own != nullptr);
        if ((m.flags & vmapfmt::MAT_TINTED) && m.texture2 < h.textures.count)
            tintfmt::shader_tint(m.color[0], m.color[1], v.textures[m.texture2].full_width, v.textures[m.texture2].full_height,
                                 mats_[i].tint);
        if (mats_[i].flags & vmapfmt::MAT_TRANSLUCENT) { any_translucent_ = true; ++n_trans; }
        if (m.flags & vmapfmt::MAT_ALPHATEST) ++n_alpha;
        if ((m.flags & vmapfmt::MAT_BLEND2) && m.texture2 != vmapfmt::kNone) ++n_blend;
    }
    if (own) load_looks(*own, h);
    // Visibility: one block holding the nodes, leaves, PVS bytes, chunk clusters and a row.
    vis_ = vmapfmt::VmapView();
    pvs_cluster_ = -2;
    if (v.vis_nodes) {
        vis_hdr_ = h;
        const size_t n_nodes = h.vis_nodes.count * sizeof(vmapfmt::VisNode), n_leaves = h.vis_leaves.count * sizeof(int16_t);
        const size_t n_pvs = h.pvs.count, n_cc = h.chunk_clusters.count * sizeof(uint16_t), n_row = (h.cluster_count + 7) / 8;
        auto up4 = [](size_t x) { return (x + 3) & ~size_t(3); };
        vis_mem_ = malloc(up4(n_nodes) + up4(n_leaves) + up4(n_pvs) + up4(n_cc) + up4(n_row));
        if (vis_mem_) {
            uint8_t* p = static_cast<uint8_t*>(vis_mem_);
            vis_.header = &vis_hdr_;
            memcpy(p, v.vis_nodes, n_nodes); vis_.vis_nodes = reinterpret_cast<const vmapfmt::VisNode*>(p); p += up4(n_nodes);
            memcpy(p, v.vis_leaves, n_leaves); vis_.vis_leaves = reinterpret_cast<const int16_t*>(p); p += up4(n_leaves);
            memcpy(p, v.pvs, n_pvs); vis_.pvs = p; p += up4(n_pvs);
            if (n_cc) memcpy(p, v.chunk_clusters, n_cc);
            vis_.chunk_clusters = reinterpret_cast<const uint16_t*>(p); p += up4(n_cc);
            pvs_bits_ = p;
        }
        LOGI("visibility: %u clusters, %u nodes, %u leaves, PVS %u KB, %u chunk cluster entries%s", h.cluster_count, h.vis_nodes.count,
             h.vis_leaves.count, static_cast<unsigned>(n_pvs / 1024), h.chunk_clusters.count, vis_mem_ ? "" : " (out of memory: off)");
    } else {
        LOGI("visibility: none in this map (every chunk drawn)");
    }
    // Instanced props (phase B).
    if (h.prop_instances.count && h.prop_instances.count <= 65535) {
        pmodel_count_ = h.prop_models.count;
        prop_stride_ = vmapfmt::prop_vertex_size(h.version);
        prop_normals_ = h.version >= 12;
        if (!prop_normals_) LOGI("props: vmap v%u has no prop normals; the flashlight lights the world only (reconvert the map)", h.version);
        pmodels_ = static_cast<PropModelInfo*>(calloc(pmodel_count_, sizeof(PropModelInfo)));
        pdraw_count_ = h.prop_draws.count;
        pdraws_ = static_cast<DrawInfo*>(malloc(sizeof(DrawInfo) * (pdraw_count_ ? pdraw_count_ : 1)));
        pinst_count_ = h.prop_instances.count;
        pinst_ = static_cast<PropInstInfo*>(calloc(pinst_count_, sizeof(PropInstInfo)));
        pvis_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * pinst_count_));
        ptrans_ = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * pinst_count_));
        ptrans_dist_ = static_cast<float*>(malloc(sizeof(float) * pinst_count_));
        palpha_ = static_cast<float*>(malloc(sizeof(float) * pinst_count_));
        pvis_lit_ = static_cast<uint8_t*>(calloc(pinst_count_ ? pinst_count_ : 1, 1));  // v0.64.0
        {  // v0.63.3 the quick look's data (prop_cull.h)
            const uint32_t words = (pinst_count_ + 31) / 32;
            pdyn_ = static_cast<uint32_t*>(calloc(words, sizeof(uint32_t)));
            pcand_ = static_cast<uint32_t*>(calloc(words, sizeof(uint32_t)));
            pboxes_.make(pinst_count_, [&](uint32_t i, float mn[3], float mx[3]) {
                memcpy(mn, v.prop_instances[i].bounds_min, 12);
                memcpy(mx, v.prop_instances[i].bounds_max, 12);
            });
            for (uint32_t i = 0; pdyn_ && i < pinst_count_; ++i) {
                const vmapfmt::PropInstance& pi = v.prop_instances[i];
                // [Ours] ent::System only ever changes the state of an entity's props and of
                // break pieces (door damage stages are pieces too).
                if (pi.entity != vmapfmt::kNone || (pi.flags & vmapfmt::PROP_BREAK_PIECE)) pdyn_[i / 32] |= 1u << (i % 32);
            }
            for (uint32_t i = 0; pdyn_ && i < h.prop_breaks.count; ++i)
                if (v.prop_breaks[i].piece < pinst_count_) pdyn_[v.prop_breaks[i].piece / 32] |= 1u << (v.prop_breaks[i].piece % 32);
            pcull_off_ = !pboxes_.ok() || !pdyn_ || !pcand_;
            pcull_frames_ = pcull_checks_ = pcull_skipped_ = 0;
        }
        for (uint32_t i = 0; i < pdraw_count_; ++i)
            pdraws_[i] = {v.prop_draws[i].material, v.prop_draws[i].lightmap, v.prop_draws[i].first_index, v.prop_draws[i].index_count};
        std::vector<uint32_t> shown(pmodel_count_);  // v1.0.6 how many of a model's draws the survivors see: those come first
        for (uint32_t m = 0; m < pmodel_count_; ++m) {
            const vmapfmt::PropModel& pm = v.prop_models[m];
            for (uint32_t k = 0; k < pm.draw_count; ++k) {
                const DrawInfo d = pdraws_[pm.first_draw + k];
                if (d.material < material_count_ && only_for_infected(v.str(v.materials[d.material].name))) continue;
                pdraws_[pm.first_draw + shown[m]++] = d;
            }
        }
        glGenBuffers(1, &prop_ibo_);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prop_ibo_);
        {
            const uint16_t* pind = reinterpret_cast<const uint16_t*>(fetch(v.prop_indices, 3, 0, h.prop_indices.count * sizeof(uint16_t)));
            if (h.prop_indices.count && !pind) fail = true;
            for (uint32_t m = 0; m < h.prop_models.count && pind && !v.prop_indices && !fail; ++m) {
                const vmapfmt::PropModel& pm = v.prop_models[m];
                for (uint32_t k = 0; k < pm.draw_count && !fail; ++k) {
                    const vmapfmt::Draw& d = v.prop_draws[pm.first_draw + k];
                    for (uint32_t i = 0; i < d.index_count; ++i)
                        if (pind[d.first_index + i] >= pm.vertex_count) {
                            LOGI("props: index outside its model (model %u)", m);
                            fail = true;
                            break;
                        }
                }
            }
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, h.prop_indices.count * sizeof(uint16_t), fail ? nullptr : pind, kPropGeometryUsage);
#ifdef L4D2VITA_GUARD
            guard::watch("prop indices", 0, glMapBuffer(GL_ELEMENT_ARRAY_BUFFER, GL_READ_ONLY), h.prop_indices.count * sizeof(uint16_t));
#endif
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        for (uint32_t m = 0; m < pmodel_count_; ++m) {
            const vmapfmt::PropModel& pm = v.prop_models[m];
            pmodels_[m].first_draw = pm.first_draw;
            pmodels_[m].draw_count = shown[m];
            glGenBuffers(1, &pmodels_[m].vbo);
            glBindBuffer(GL_ARRAY_BUFFER, pmodels_[m].vbo);
            const uint8_t* pv = fetch(v.prop_vertices, 2, size_t(pm.first_vertex) * prop_stride_,
                                      pm.vertex_count * prop_stride_);
            if (pm.vertex_count && !pv) fail = true;
            glBufferData(GL_ARRAY_BUFFER, pm.vertex_count * prop_stride_, pv, kPropGeometryUsage);
#ifdef L4D2VITA_GUARD
            guard::watch("prop model", static_cast<int>(m), glMapBuffer(GL_ARRAY_BUFFER, GL_READ_ONLY), pm.vertex_count * prop_stride_);
#endif
        }
        any_prop_translucent_ = false;
        std::unordered_map<uint64_t, unsigned> color_blocks;  // key (hash and size) -> buffer
        size_t shared_color_bytes = 0;
        for (uint32_t i = 0; i < pinst_count_; ++i) {
            const vmapfmt::PropInstance& pi = v.prop_instances[i];
            PropInstInfo& o = pinst_[i];
            rmath::Mat4 mm = rmath::identity();
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) mm.at(r, c) = pi.xform[r * 4 + c];
            memcpy(o.model, mm.m, sizeof o.model);
            memcpy(o.mn, pi.bounds_min, sizeof o.mn);
            memcpy(o.mx, pi.bounds_max, sizeof o.mx);
            o.model_index = pi.model;
            o.first_cluster = pi.first_cluster;
            o.cluster_count = pi.cluster_count;
            o.flags = pi.flags;
            o.fade = propfade::set_fade(pi.fade_scale, pi.fade_min, pi.fade_max);
            o.paint = 0;  // v0.66.4
            if (pi.flags & vmapfmt::PROP_TRANSLUCENT) any_prop_translucent_ = true;
            const uint32_t cbytes = v.prop_models[pi.model].vertex_count * 4u;
            const uint8_t* pc = fetch(v.prop_colors, 4, size_t(pi.first_color) * 4, cbytes);
            if (cbytes && !pc) fail = true;
            // v0.49 (VRAM audit phase 2): an instance whose baked colours match an earlier one's
            // byte for byte draws from that one's buffer.
            o.color_vbo = 0;
            o.color_shared = false;
            const uint64_t key = pc ? (fnv1a(pc, cbytes) ^ (uint64_t(cbytes) << 40)) : 0;
            // v0.66.4 one that a changing lamp reaches has its own: it is lit in place.
            const bool lamps = pc && cbytes && g_lamp_light && g_lamp_light->reaches_prop(i);
            if (pc && cbytes && !lamps) {
                const auto it = color_blocks.find(key);
                if (it != color_blocks.end()) {  // 64-bit hash with the size folded in
                    o.color_vbo = it->second;
                    o.color_shared = true;
                    shared_color_bytes += cbytes;
                }
            }
            if (!o.color_shared) {
                glGenBuffers(1, &o.color_vbo);
                glBindBuffer(GL_ARRAY_BUFFER, o.color_vbo);
                glBufferData(GL_ARRAY_BUFFER, cbytes, pc, kPropGeometryUsage);
                if (lamps) {
                    // [vitaGL source] without an invalidating flag that is the buffer's own memory, for good.
                    g_lamp_light->prop(i, pc, static_cast<uint8_t*>(glMapBuffer(GL_ARRAY_BUFFER, GL_READ_WRITE)));
                    glUnmapBuffer(GL_ARRAY_BUFFER);
                } else if (pc && cbytes) {
                    color_blocks.emplace(key, o.color_vbo);
                }
            }
        }
        for (uint32_t k = 0; own && k < own->header->paints.count; ++k) {
            const vlampfmt::Paint& q = own->paints[k];
            if (q.instance < pinst_count_) pinst_[q.instance].paint = kPainted | q.rgb[0] | uint32_t(q.rgb[1]) << 8 | uint32_t(q.rgb[2]) << 16;
        }
        LOGI("props: %u instances share another's colours (%u KB not uploaded)", shared_colors_count(pinst_, pinst_count_),
             static_cast<unsigned>(shared_color_bytes / 1024));
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        LOGI("props: %u models (%u verts, %u KB), %u indices (%u KB), %u instances (colours %u KB)", pmodel_count_, h.prop_vertices.count,
             static_cast<unsigned>(h.prop_vertices.count * prop_stride_ / 1024u), h.prop_indices.count,
             static_cast<unsigned>(h.prop_indices.count * 2 / 1024), pinst_count_, static_cast<unsigned>(h.prop_colors.count * 4 / 1024));
    } else if (h.prop_instances.count) {
        LOGI("props: %u instances is more than this renderer indexes (65535): not drawn", h.prop_instances.count);
    }
    LOGI("world loaded: %u verts (%u KB), %u indices (%u KB), %u chunks, %u draws (%u lightmapped), %u materials (%u alphatest, "
         "%u translucent, %u blended)",
         h.vertices.count, static_cast<unsigned>(h.vertices.count * sizeof(vmapfmt::Vertex) / 1024), h.indices.count,
         static_cast<unsigned>(h.indices.count * 2 / 1024), chunk_count_, draw_count_, lit_draws_, material_count_, n_alpha, n_trans, n_blend);
    if (fail) {
        LOGI("world: GPU data could not be read (streamed from the file)");
        unload();
        return false;
    }
    return true;
}

// v0.66.6 [Data] the DecalModulate materials on the maps' own faces, all there are in the game's 61 maps: a map converted
// before 0.66.6 does not say so, and a shadow lay on c7m1's harbour as a white sheet.
bool WorldRenderer::is_mod2x(const char* name) {
    for (const char* k : {"effects/docks_shadow", "decals/bloodstain_002", "decals/bloodstain_101", "lighthouse/graffiti/team/pro_na_gang_black"})
        if (!strcmp(name, k)) return true;
    return false;
}

// v1.0.6 [Data] The materials with a "PlayerTeam" 3 on the game's models, all there are: the glow on what only the infected
// break, and the signs that keep them on their side. [Bin] client.dll 0x10293230: 0, the material's alpha, for everybody
// else. (The converter leaves such faces of the map itself out, vmt::Material::hidden_from; not these.)
bool WorldRenderer::only_for_infected(const char* name) {
    for (const char* k : {"models/effects/tankwall", "effects/tankwall", "effects/tankwall_128scale", "tools/hulkwall", "tools/hulkwallglow",
                          "models/props_misc/wrongway_sign01", "models/props_misc/wrongway_sign01_optimized", "models/lighthouse/spawn_boundary"})
        if (!strcasecmp(name, k)) return true;
    return false;
}

void WorldRenderer::plain_look(MatInfo& m, bool known) {
    m.look = 0;
    m.kind = Kind::Plain;
    m.fog = kFogMap;
    m.picture = m.texture;
    for (int k = 0; k < 3; ++k) m.raw[k] = m.tone[k] = 1.f;
    for (int k = 0; k < 4; ++k) {
        m.uv[k] = k < 2 ? 1.f : 0.f;
        m.glow[k] = 0.f;
    }
    m.cut = known ? vlampfmt::kAlphaRef : .5f;  // (.5: this renderer's own, for maps converted before 0.66.4)
    if (m.flags & vmapfmt::MAT_MOD2X) {  // v0.66.6 what is behind has the exposure already
        m.kind = Kind::Unlit;
        m.fog = kFogGrey;
        return;
    }
    if (known && (m.flags & vmapfmt::MAT_UNLIT)) {  // [SDK] UnlitGeneric: the picture, times the exposure as everything
        m.kind = Kind::Unlit;
        for (float& t : m.tone) t = tone::shown_light(exposure_);
    }
}

// v0.66.4 maps/<name>.vlamp's looks onto the materials.
void WorldRenderer::load_looks(const vlampfmt::View& v, const vmapfmt::VmapHeader& h) {
    using namespace vlampfmt;
    uint32_t glow = 0, colours = 0;
    for (uint32_t i = 0; i < v.header->looks.count; ++i) {
        Look l = v.looks[i];
        if (l.material >= material_count_) continue;
        MatInfo& m = mats_[l.material];
        if (m.flags & vmapfmt::MAT_MOD2X) continue;
        const bool second = m.texture2 != vmapfmt::kNone && m.texture2 < h.textures.count;
        if ((l.flags & (kGlowMask | kTwoPictures)) && !second) l.flags &= ~uint32_t(kGlowMask | kTwoPictures);
        if ((l.flags & kFrames) && (l.first_frame > h.textures.count || l.frame_count - 1 > h.textures.count - l.first_frame)) l.flags &= ~uint32_t(kFrames);
        m.look = l.flags;
        const bool unlit = m.kind == Kind::Unlit;
        const float e = unlit ? tone::shown_light(exposure_) : 1.f;
        for (int k = 0; k < 3; ++k) {
            m.raw[k] = l.color[k];
            m.tone[k] = tone::shown(l.color[k]) * e;
        }
        colours += l.color[0] != 1.f || l.color[1] != 1.f || l.color[2] != 1.f;
        if (l.alpha_ref > 0.f) m.cut = l.alpha_ref;
        m.fog = l.flags & kUnfogged ? kFogNone : l.flags & kAdds ? kFogBlack : kFogMap;  // [SDK] what adds light fades to black in the fog
        if (unlit) {
            if (l.flags & kTwoPictures) m.kind = Kind::UnlitTwo;
        } else if (l.flags & kSelfLit) {
            m.kind = Kind::SelfLit;
            m.glow[3] = l.flags & kGlowMask ? 1.f : 0.f;
            ++glow;
        } else if (l.flags & kPaintByAlpha) {
            m.kind = Kind::Painted;
        } else if (l.flags & kMoves) {
            m.kind = Kind::Sliding;
        }
        for (int k = 0; k < 2; ++k) {
            m.uv[k] = l.flags & kMoves ? l.uv_scale[k] : 1.f;
            m.uv[2 + k] = 0.f;
        }
        for (int k = 0; k < 3; ++k) m.glow[k] = tone::glow(l, k, 0) * exposure_;
        if (l.flags & (kMoves | kFrames | kPulse)) moving_.push_back(l);
    }
    LOGI("materials: %u with keys of their own (%u glow, %u coloured, %u move), %u painted props, exposure %.2f", v.header->looks.count, glow, colours,
         static_cast<unsigned>(moving_.size()), v.header->paints.count, static_cast<double>(exposure_));
}

void WorldRenderer::set_time(double t) {
    for (const vlampfmt::Look& l : moving_) {
        MatInfo& m = mats_[l.material];
        if (l.flags & vlampfmt::kMoves)
            for (int k = 0; k < 2; ++k) m.uv[2 + k] = tone::slid(l, k, t);
        if (l.flags & vlampfmt::kPulse)
            for (int k = 0; k < 3; ++k) m.glow[k] = tone::glow(l, k, t) * exposure_;
        if (l.flags & vlampfmt::kFrames) {
            const uint32_t f = tone::frame(l, t);
            m.picture = f ? l.first_frame + f - 1 : m.texture;
        }
    }
}

uint32_t WorldRenderer::load_envmaps(const venvfmt::View& v, const char* data_dir) {
    if (!mats_ || !v.header || !have_env_) return 0;
    uint32_t bytes = 0;
    cubes_.assign(v.header->cube_count, 0u);
    for (uint32_t c = 0; c < v.header->cube_count; ++c) {
        const uint32_t n = v.cubes[c].size;
        glGenTextures(1, &cubes_[c]);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cubes_[c]);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        for (int f = 0; f < 6; ++f)
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGB, static_cast<GLsizei>(n), static_cast<GLsizei>(n), 0, GL_RGB,
                         GL_UNSIGNED_BYTE, v.face(c, f));
        bytes += n * n * 3 * 6;
    }
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    envs_.clear();
    uint32_t used = 0;
    for (uint32_t i = 0; i < v.header->material_count; ++i) {
        const venvfmt::VenvMaterial& vm = v.materials[i];
        if (vm.material >= material_count_) continue;
        EnvInfo e;
        e.cube = cubes_[vm.cube];
        e.mask_tex = 0;
        if (const char* mn = v.mask_name(vm)) {
            uint32_t mb = 0;
            bool shared = false;
            e.mask_tex = acquire_vtex(data_dir, mn, TexFilter::Bilinear, &mb, &shared);
            if (e.mask_tex && !shared) bytes += mb;
            if (!e.mask_tex) LOGI("reflections: mask %s missing; full strength", mn);
        }
        // v0.66.4 [SDK] the material's colour counts for its own picture, not for what it reflects: taken out
        // here, since the shader multiplies both by it.
        for (int k = 0; k < 3; ++k) e.tint[k] = vm.mask == venvfmt::MASK_IMPOSTER ? vm.tint[k] : vm.tint[k] / fmaxf(mats_[vm.material].tone[k], .02f);
        e.tint[3] = vm.mask == venvfmt::MASK_TEXTURE_ALPHA && e.mask_tex ? 1.f : 0.f;
        e.params[0] = vm.mask == venvfmt::MASK_INV_BASE_ALPHA ? 1.f : 0.f;
        e.params[1] = vm.contrast;
        e.params[2] = vm.saturation;
        e.params[3] = vm.fresnel;
        e.imposter = vm.mask == venvfmt::MASK_IMPOSTER;
        mats_[vm.material].env = static_cast<int32_t>(envs_.size());
        envs_.push_back(e);
        ++used;
    }
    LOGI("reflections: %u materials, %u cube maps, %u KB", used, v.header->cube_count, bytes / 1024);
    return bytes;
}

void WorldRenderer::unload() {
    if (!cubes_.empty()) glDeleteTextures(static_cast<GLsizei>(cubes_.size()), cubes_.data());
    cubes_.clear();
    for (const EnvInfo& e : envs_)
        if (e.mask_tex) release_vtex(e.mask_tex);  // one reference per material
    envs_.clear();
    for (uint32_t i = 0; i < chunk_count_; ++i)
        if (chunks_[i].vbo) glDeleteBuffers(1, &chunks_[i].vbo);
    if (ibo_) glDeleteBuffers(1, &ibo_);
    vbo_ = ibo_ = 0;
    free(chunks_); chunks_ = nullptr; chunk_count_ = 0;
    free(vis_mem_); vis_mem_ = nullptr; pvs_bits_ = nullptr;
    for (uint32_t i = 0; i < pmodel_count_; ++i)
        if (pmodels_[i].vbo) glDeleteBuffers(1, &pmodels_[i].vbo);
    for (uint32_t i = 0; i < pinst_count_; ++i)
        if (pinst_[i].color_vbo && !pinst_[i].color_shared) glDeleteBuffers(1, &pinst_[i].color_vbo);
    if (prop_ibo_) glDeleteBuffers(1, &prop_ibo_);
    prop_ibo_ = 0;
    free(pmodels_); pmodels_ = nullptr; pmodel_count_ = 0;
    free(pdraws_); pdraws_ = nullptr; pdraw_count_ = 0;
    free(pinst_); pinst_ = nullptr; pinst_count_ = 0;
    free(pvis_); pvis_ = nullptr; pvis_count_ = 0;
    pboxes_.clear();
    free(pdyn_); pdyn_ = nullptr;
    free(pcand_); pcand_ = nullptr;
    free(ptrans_); ptrans_ = nullptr;
    free(ptrans_dist_); ptrans_dist_ = nullptr; ptrans_count_ = 0;
    free(palpha_); palpha_ = nullptr;
    free(pvis_lit_); pvis_lit_ = nullptr;
    any_prop_translucent_ = false;
    vis_ = vmapfmt::VmapView();
    pvs_cluster_ = -2;
    free(visible_); visible_ = nullptr;
    free(visible_dist_); visible_dist_ = nullptr;
    free(calpha_); calpha_ = nullptr;
    free(vis_lit_); vis_lit_ = nullptr;
    fading_chunks_ = 0;
    visible_count_ = 0;
    free(draws_); draws_ = nullptr; draw_count_ = 0;
    free(mats_); mats_ = nullptr; material_count_ = 0;
    moving_.clear();
    exposure_ = 0.f;
}

// v0.54.2: glUniform4fv only when the program doesn't already hold these exact bits.
void WorldRenderer::set_vec4(int pi, int loc, const float v[4], float (UniformCache::*val)[4], bool UniformCache::*has) {
    UniformCache& u = ucache_[pi];
    float* held = u.*val;
    if (u.*has && memcmp(held, v, 4 * sizeof(float)) == 0) return;
    glUniform4fv(loc, 1, v);
    memcpy(held, v, 4 * sizeof(float));
    u.*has = true;
}

// uFade: a fading draw's alpha, and whether the picture's own counts.
void WorldRenderer::set_fade(int pi, const Program& p, float alpha, float own) {
    if (p.fade == -1) return;
    UniformCache& u = ucache_[pi];
    const float v[2] = {alpha, own};
    if (u.has_fade && memcmp(u.fade, v, sizeof v) == 0) return;
    glUniform2f(p.fade, v[0], v[1]);
    memcpy(u.fade, v, sizeof v);
    u.has_fade = true;
}

// v0.66.4 the scene's dimming (flashlight.h g_scene) is part of the exposure, as in the game, so that the limit on the
// fog's brightness holds for both together.
void WorldRenderer::shown_fog(float out[3]) const {
    if (exposure_ > 0.f) {
        tone::fog(fog_.color, exposure_ * powf(g_scene, tone::kGamma), out);
        return;
    }
    for (int k = 0; k < 3; ++k) out[k] = fog_.color[k] * g_scene;
}

// v0.66.4 A program's first use in a frame: what it needs to know of the frame. (Before, every program was told
// every frame.)
void WorldRenderer::prepare(int pi, const Program& p) {
    ready_[pi] = true;
    mvp_state_[pi] = kStale;
    fog_state_[pi] = kFogMap;
    ucache_[pi] = UniformCache();
    const FrameState& f = frame_;
    if (p.light != -1) glUniform3f(p.light, f.light[0], f.light[1], f.light[2]);
    if (p.mode != -1) glUniform1f(p.mode, f.mode);
    if (p.tex != -1) glUniform1i(p.tex, 0);
    if (p.tex2 != -1) glUniform1i(p.tex2, 1);
    if (p.lightmap != -1) glUniform1i(p.lightmap, 2);
    if (p.env != -1) glUniform1i(p.env, 3);
    if (p.env_mask != -1) glUniform1i(p.env_mask, 4);
    if (p.eye != -1) glUniform3f(p.eye, f.eye[0], f.eye[1], f.eye[2]);
    if (p.fog != -1) glUniform4fv(p.fog, 3, f.fog_u);
    if (p.fog_color != -1) glUniform3f(p.fog_color, f.fog_rgb[0], f.fog_rgb[1], f.fog_rgb[2]);
    if (p.cookie == -1) return;
    // v0.64.0 the same-pass flashlight's (or the other light's).
    const Flashlight* fl = g_flashlight;
    glUniformMatrix4fv(p.flash_vp, 1, GL_FALSE, f.flash_tex.m);
    glUniform3f(p.flash_pos, fl->pos[0], fl->pos[1], fl->pos[2]);
    glUniform4f(p.atten, Flashlight::kConstant, Flashlight::kLinear, Flashlight::kQuadratic, fl->far_z * fl->far_z);  // v1.0.6 .w
    glUniform1f(p.flash_far, 1.f / (0.4f * fl->far_z));
    glUniform1i(p.cookie, 5);
}

// v0.66.4 the fog of the draw about to be made: the map's, none ($nofog), or to black (what adds light).
void WorldRenderer::set_fog(int pi, const Program& p, uint8_t want) {
    if (p.fog == -1 || p.fog_color == -1) return;
    const uint8_t held = fog_state_[pi];
    fog_state_[pi] = want;
    if ((held == kFogNone) != (want == kFogNone)) {
        float u[12];
        memcpy(u, frame_.fog_u, sizeof u);
        if (want == kFogNone) u[2] = 0.f;  // the most of it (rmath::fog_uniforms)
        glUniform4fv(p.fog, 3, u);
    }
    auto colour_of = [](uint8_t use) { return use == kFogBlack || use == kFogGrey ? use : static_cast<uint8_t>(kFogMap); };
    if (colour_of(held) != colour_of(want)) {
        const float* c = frame_.fog_rgb;
        if (want == kFogBlack) glUniform3f(p.fog_color, 0.f, 0.f, 0.f);
        else if (want == kFogGrey) glUniform3f(p.fog_color, .5f, .5f, .5f);
        else glUniform3f(p.fog_color, c[0], c[1], c[2]);
    }
}

// v0.66.4 what a draw's material (and its prop's paint) make of its colours.
WorldRenderer::Colours WorldRenderer::colours(const MatInfo& m, uint32_t paint) const {
    Colours c;
    float raw[3];
    const bool painted = (paint & kPainted) && !(m.look & vlampfmt::kNeverPainted);
    for (int k = 0; k < 3; ++k) raw[k] = m.raw[k] * (painted ? static_cast<float>((paint >> (8 * k)) & 255u) * (1.f / 255.f) : 1.f);
    c.any = raw[0] != 1.f || raw[1] != 1.f || raw[2] != 1.f;
    const float e = m.kind == Kind::Unlit || m.kind == Kind::UnlitTwo ? tone::shown_light(exposure_) : 1.f;
    for (int k = 0; k < 3; ++k) {
        c.shown[k] = painted ? tone::shown(raw[k]) * e : m.tone[k];
        c.raw[k] = raw[k];
    }
    return c;
}

WorldRenderer::Pick WorldRenderer::pick(uint32_t c, const DrawInfo& dr, const MatInfo& m, ShadeMode mode) const {
    Pick k;
    const bool textured = mode == ShadeMode::Textured;
    const bool use_lightmaps = mode == ShadeMode::Textured || mode == ShadeMode::MaterialLit;
    k.is_trans = (m.flags & vmapfmt::MAT_TRANSLUCENT) != 0;
    k.is_alpha = textured && !k.is_trans && (m.flags & vmapfmt::MAT_ALPHATEST);
    // v0.62.8: a brush model an areaportal window draws faded: every draw of it, blended, in the
    // translucent pass only.
    const float wblend = calpha_ ? calpha_[c] : 1.f;
    k.wfade = wblend < 1.f && textured;
    k.two = textured && (m.flags & vmapfmt::MAT_BLEND2) && m.texture2 != vmapfmt::kNone;
    const bool vcol = use_lightmaps && dr.lightmap == vmapfmt::kVertexColor && !k.two;
    k.lit = use_lightmaps && dr.lightmap != vmapfmt::kNone && dr.lightmap != vmapfmt::kVertexColor;
    // v0.62.8 WindowImposter materials: the cube map along the eye ray (any pass).
    k.imposter = textured && m.env >= 0 && envs_[static_cast<size_t>(m.env)].imposter && prog_[set_][kWindow].id;
    k.env = !k.imposter && textured && k.lit && !k.two && m.env >= 0 && have_env_ && prog_[set_][kLitEnv].id &&
            !envs_[static_cast<size_t>(m.env)].imposter && !k.wfade;
    k.fade_prog = k.wfade && !k.imposter && prog_[set_][k.lit ? kLitFade : kBaseFade].id;
    k.pi = k.imposter    ? kWindow
         : k.fade_prog   ? (k.lit ? kLitFade : kBaseFade)
         : k.env ? (k.is_alpha ? kLitEnvAlpha : kLitEnv)
         : vcol ? (k.is_alpha ? kVcolBaseAlpha : kVcolBase)
                : (k.two ? (k.is_alpha ? kBlendAlpha : kBlend) : (k.is_alpha ? kBaseAlpha : kBase)) + (k.lit ? kLitBase : 0);
    k.second = k.two ? m.texture2 : vmapfmt::kNone;
    if (textured && !k.imposter && m.kind != Kind::Plain) {  // v0.66.4 the material's own keys
        const bool unlit = m.kind == Kind::Unlit || m.kind == Kind::UnlitTwo;
        const int own = m.kind == Kind::UnlitTwo                          ? kUnlitTwo
                        : unlit                                           ? (k.wfade ? kUnlitFade : k.is_alpha ? kUnlitAlpha : kUnlit)
                        : k.wfade || k.is_alpha || k.is_trans || k.two    ? -1
                        : m.kind == Kind::SelfLit                         ? (vcol ? kSelfVcol : k.lit && !k.env ? kSelfLit : -1)
                        : m.kind == Kind::Painted && vcol && m.look_coloured() ? kPaintVcol
                        : m.kind == Kind::Sliding && vcol                 ? kMoveVcol
                                                                          : -1;
        if (own >= 0 && prog_[set_][own].id) {
            k.pi = own;
            k.fade_prog = own == kUnlitFade || own == kUnlitTwo;
            if (unlit) k.lit = k.two = k.env = false;
            k.second = own == kUnlitTwo || (own == kSelfVcol && (m.look & vlampfmt::kGlowMask)) ? m.texture2 : vmapfmt::kNone;
        }
    }
    // v0.62.8: the Black shader's materials (no texture, colour 0 0 0 from the converter) draw
    // black in the textured view too ([SDK] Black: a flat black surface).
    k.black = textured && !k.imposter && (m.flags & vmapfmt::MAT_NO_TEXTURE) && m.color[0] == 0.f && m.color[1] == 0.f &&
              m.color[2] == 0.f;
    return k;
}

void WorldRenderer::draw_pass(Pass pass, ShadeMode mode, const TextureCache& tex, const rmath::Mat4& vp, DrawStats& s) {
    unsigned bound = 0, bound2 = 0, bound_lm = 0, bound_env = 0, bound_mask = 0;
    const Program* cur = nullptr;
    const bool textured = mode == ShadeMode::Textured;
    Blend adds = kOver;  // v0.66.4 blended by adding
    const bool back_to_front = pass == Pass::Translucent;
    for (uint32_t k = 0; k < visible_count_; ++k) {
        const uint32_t c = visible_[back_to_front ? visible_count_ - 1 - k : k];
        const ChunkInfo& ch = chunks_[c];
        bool pointers_set = false;
        // A moved brush model: its own uMVP (view-projection x translation).
        const ent::Xf* off = chunk_xf(c);
        rmath::Mat4 cmvp;
        if (off) cmvp = rmath::mul(vp, xf_matrix(*off));
        const int want = off ? static_cast<int>(c) : -1;
        float cc[4];
        if (mode == ShadeMode::Chunks) chunk_color(c, cc);
        // v0.64.0 the flashlight in this pass: an opaque draw of a chunk in its light.
        const bool in_light = flash_merge_ && (pass == Pass::Opaque || (flash_cine_ && pass == Pass::AlphaTest)) && vis_lit_[k];
        for (uint32_t d = 0; d < ch.draw_count; ++d) {
            const DrawInfo& dr = draws_[ch.first_draw + d];
            if (left_out(dr.material)) continue;  // v0.65.0
            const MatInfo& m = mats_[dr.material];
            const bool is_trans = (m.flags & vmapfmt::MAT_TRANSLUCENT) != 0;
            const bool is_alpha = textured && !is_trans && (m.flags & vmapfmt::MAT_ALPHATEST);
            // v0.62.8: a brush model an areaportal window draws faded: every draw of it, blended,
            // in the translucent pass only.
            const float wblend = calpha_ ? calpha_[c] : 1.f;
            const bool wfade = wblend < 1.f && textured;
            if (wfade) {
                if (pass != Pass::Translucent) continue;
            } else {
                switch (pass) {
                    case Pass::Opaque: if (is_trans || is_alpha) continue; break;
                    case Pass::AlphaTest: if (!is_alpha) continue; break;
                    case Pass::Translucent: if (!is_trans) continue; break;
                }
            }
            if ((tweaks_.skip & SKIP_PROPS) && dr.lightmap == vmapfmt::kVertexColor) continue;
            if (!pointers_set) {
                // Chunk-relative 16-bit indices into the chunk's own VBO.
                glBindBuffer(GL_ARRAY_BUFFER, ch.vbo);
                const uintptr_t base = 0;
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, pos)));
                glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, uv)));
                glVertexAttribPointer(2, 4, GL_BYTE, GL_TRUE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, normal)));
                glVertexAttribPointer(3, 2, GL_UNSIGNED_SHORT, GL_TRUE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, lm)));
                glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(vmapfmt::Vertex),
                                      reinterpret_cast<void*>(base + offsetof(vmapfmt::Vertex, lm)));
                pointers_set = true;
            }

            const Pick pk = pick(c, dr, m, mode);
            const bool lit = pk.lit, imposter = pk.imposter, env = pk.env;
            const int fpi = in_light && !(m.flags & vmapfmt::MAT_UNLIT) ? flash_program(pk) : -1;  // v0.64.0
            const int pi = fpi >= 0 ? fpi : pk.pi;
            const Program& p = prog_[set_][pi];
            if (&p != cur) {
                glUseProgram(p.id);
                cur = &p;
                ++s.program_switches;
                if (!ready_[pi]) prepare(pi, p);
            }
            if (textured && fog_state_[pi] != m.fog) set_fog(pi, p, m.fog);
            if (back_to_front) blend(adds, !textured ? kOver : m.flags & vmapfmt::MAT_MOD2X ? kDoubling : m.look & vlampfmt::kAdds ? kAdding : kOver);
            const unsigned t = textured ? tex.get(m.picture) : tex.white();
            if (t != bound) {
                glBindTexture(GL_TEXTURE_2D, t);
                bound = t;
                ++s.texture_binds;
            }
            if (p.tex2 != -1) {  // the second layer (v0.66.4: the glow's mask, the second picture) on texture unit 1
                const unsigned t2 = pk.second != vmapfmt::kNone ? tex.get(pk.second) : tex.white();
                if (t2 != bound2) {
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, t2);
                    glActiveTexture(GL_TEXTURE0);
                    bound2 = t2;
                    ++s.texture_binds;
                }
            }
            if (lit) {  // baked lighting: lightmap page on unit 2
                const unsigned lm = tex.get(dr.lightmap);
                if (lm != bound_lm) {
                    glActiveTexture(GL_TEXTURE2);
                    glBindTexture(GL_TEXTURE_2D, lm);
                    glActiveTexture(GL_TEXTURE0);
                    bound_lm = lm;
                    ++s.texture_binds;
                }
            }
            if (p.fade != -1) set_fade(pi, p, wfade ? wblend : 1.f, is_trans ? 1.f : 0.f);  // v0.62.8 the window's blend (1 when not faded)
            if (p.cut != -1) set_cut(pi, p, m.cut);
            if (imposter) {  // v0.62.8 the cube map on unit 3
                const EnvInfo& e = envs_[static_cast<size_t>(m.env)];
                if (e.cube != bound_env) {
                    glActiveTexture(GL_TEXTURE3);
                    glBindTexture(GL_TEXTURE_CUBE_MAP, e.cube);
                    glActiveTexture(GL_TEXTURE0);
                    bound_env = e.cube;
                    ++s.texture_binds;
                }
            }
            if (env) {  // v0.49: the cube map on unit 3 and this material's envmap parameters
                const EnvInfo& e = envs_[static_cast<size_t>(m.env)];
                if (e.cube != bound_env) {
                    glActiveTexture(GL_TEXTURE3);
                    glBindTexture(GL_TEXTURE_CUBE_MAP, e.cube);
                    glActiveTexture(GL_TEXTURE0);
                    bound_env = e.cube;
                    ++s.texture_binds;
                }
                const unsigned mt = e.mask_tex ? e.mask_tex : tex.white();
                if (mt != bound_mask) {
                    glActiveTexture(GL_TEXTURE4);
                    glBindTexture(GL_TEXTURE_2D, mt);
                    glActiveTexture(GL_TEXTURE0);
                    bound_mask = mt;
                    ++s.texture_binds;
                }
                set_vec4(pi, p.env_tint, e.tint, &UniformCache::env_tint, &UniformCache::has_env_tint);
                set_vec4(pi, p.env_params, e.params, &UniformCache::env_params, &UniformCache::has_env_params);
            }
            if (mvp_state_[pi] != want) {
                glUniformMatrix4fv(p.mvp, 1, GL_FALSE, off ? cmvp.m : vp.m);
                if (p.model != -1) {  // v0.64.0 the same-pass flashlight's model matrix goes with it
                    const rmath::Mat4 model = off ? xf_matrix(*off) : rmath::identity();
                    glUniformMatrix4fv(p.model, 1, GL_FALSE, model.m);
                }
                mvp_state_[pi] = want;
            }
            const bool black = pk.black;
            if (mode == ShadeMode::Chunks || !textured) {
                set_vec4(pi, p.color, mode == ShadeMode::Chunks ? cc : m.color, &UniformCache::color, &UniformCache::has_color);
            } else if (black) {
                const float black4[4] = {0.f, 0.f, 0.f, 1.f};
                set_vec4(pi, p.color, black4, &UniformCache::color, &UniformCache::has_color);
            } else {
                Colours col;
                for (int k3 = 0; k3 < 3; ++k3) {
                    col.shown[k3] = m.tone[k3];
                    col.raw[k3] = m.raw[k3];
                }
                set_colours(pi, p, m, col);
            }
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
            ++s.draws;
            s.flash_merged += fpi >= 0;
            s.triangles += dr.index_count / 3;
        }
    }
    if (back_to_front) blend(adds, kOver);
}

// v0.66.4 [Bin] stdshader 0x1004a720: what adds light goes on with ONE, ONE, in linear light. [Ours] on display
// values: ONE, ONE_MINUS_SRC_COLOR, which comes near it, as for the glows over lamps.
void WorldRenderer::blend(Blend& now, Blend want) {
    if (now == want) return;
    now = want;
    if (want == kAdding) glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
    else if (want == kDoubling) glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
    else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void WorldRenderer::set_cut(int pi, const Program& p, float cut) {
    UniformCache& u = ucache_[pi];
    if (u.has_cut && u.cut == cut) return;
    glUniform1f(p.cut, cut);
    u.cut = cut;
    u.has_cut = true;
}

// v0.66.4 the uniforms a textured draw's colours, light of its own and sliding go into, by the program that draws it.
void WorldRenderer::set_colours(int pi, const Program& p, const MatInfo& m, const Colours& c) {
    float v[4] = {c.shown[0] * g_scene, c.shown[1] * g_scene, c.shown[2] * g_scene, 1.f};
    if (m.flags & vmapfmt::MAT_MOD2X) {
        v[0] = v[1] = v[2] = 1.f;
    } else if (pi == kSelfVcol) {  // the colour counts for the light that falls on it alone
        for (int k = 0; k < 3; ++k) v[k] = c.shown[k];
        v[3] = g_scene;
    } else if (p.paint != -1) {  // by the picture's alpha
        const float q[4] = {tone::light(c.raw[0]) - 1.f, tone::light(c.raw[1]) - 1.f, tone::light(c.raw[2]) - 1.f, 0.f};
        set_vec4(pi, p.paint, q, &UniformCache::paint, &UniformCache::has_paint);
        v[0] = v[1] = v[2] = g_scene;
    }
    set_vec4(pi, p.color, v, &UniformCache::color, &UniformCache::has_color);
    if (p.uv != -1) set_vec4(pi, p.uv, m.uv, &UniformCache::uv, &UniformCache::has_uv);
    if (p.glow != -1) set_vec4(pi, p.glow, m.glow, &UniformCache::glow, &UniformCache::has_glow);
    if (p.flash_rgb != -1) {  // the light on a held survivor is added in linear light
        const float* rgb = g_flashlight->rgb;
        float q[4] = {rgb[0], rgb[1], rgb[2], 0.f};
        if (p.paint == -1)
            for (int k = 0; k < 3; ++k) q[k] *= tone::light(c.raw[k]);
        set_vec4(pi, p.flash_rgb, q, &UniformCache::flash, &UniformCache::has_flash);
    } else if (p.flash_tone != -1) {
        float q[4] = {Flashlight::kScale, Flashlight::kScale, Flashlight::kScale, 0.f};
        if (p.paint == -1)
            for (int k = 0; k < 3; ++k) q[k] *= c.shown[k];
        set_vec4(pi, p.flash_tone, q, &UniformCache::flash, &UniformCache::has_flash);
    }
}

// Instanced props: the vertex-colour programs only (props have no normals or lightmap pages),
// so they are drawn in the textured and material views and left out of the normals and chunk
// views. Each instance sets its own uMVP (view-projection x model matrix).
void WorldRenderer::draw_props(Pass pass, ShadeMode mode, const TextureCache& tex, const rmath::Mat4& vp, DrawStats& s) {
    if (!pinst_count_ || (tweaks_.skip & SKIP_PROPS)) return;
    if (mode != ShadeMode::Textured && mode != ShadeMode::MaterialLit) return;
    const bool textured = mode == ShadeMode::Textured;
    const uint32_t* list = pass == Pass::Translucent ? ptrans_ : pvis_;
    const uint32_t n = pass == Pass::Translucent ? ptrans_count_ : pvis_count_;
    if (!n) return;
    Blend adds = kOver;
    // v0.64.0 the flashlight in this pass for the opaque draws of props in its light: their
    // normals ride on attribute 2 (unused by the other programs). v0.66.0 the light on a held
    // survivor: the alpha-tested and the tinted ones too.
    const bool merge = flash_merge_ && prop_normals_ &&
                       (flash_cine_ ? pass != Pass::Translucent : pass == Pass::Opaque && prog_[set_][kFlVcol].id);
    if (!merge) glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prop_ibo_);
    unsigned bound = 0, bound2 = 0;
    const Program* cur = nullptr;
    uint32_t bound_model = 0xFFFFFFFFu;
    for (uint32_t k = 0; k < n; ++k) {
        const PropInstInfo& in = pinst_[list[k]];
        const PropModelInfo& pm = pmodels_[in.model_index];
        // A fading prop (0.55.12: faded by distance or screen size, or a break piece fading out):
        // every draw of it, blended, in the translucent pass only.
        const float fade = palpha_[list[k]];
        const bool fading = fade < 1.f && pass == Pass::Translucent && textured;
        const bool in_light = merge && pvis_lit_[k];
        const uint32_t paint = prop_paint(list[k]);  // v0.66.4
        bool inst_ready = false;
        rmath::Mat4 mvp, model;
        const Program* mvp_for = nullptr;
        for (uint32_t d = 0; d < pm.draw_count; ++d) {
            const DrawInfo& dr = pdraws_[pm.first_draw + d];
            if (left_out(dr.material)) continue;  // v0.65.0
            const MatInfo& m = mats_[dr.material];
            const bool is_trans = (m.flags & vmapfmt::MAT_TRANSLUCENT) != 0;
            const bool is_alpha = textured && !is_trans && (m.flags & vmapfmt::MAT_ALPHATEST);
            if (!fading) {
                switch (pass) {
                    case Pass::Opaque: if (is_trans || is_alpha) continue; break;
                    case Pass::AlphaTest: if (!is_alpha) continue; break;
                    case Pass::Translucent: if (!is_trans) continue; break;
                }
            }
            if (!inst_ready) {
                if (in.model_index != bound_model) {
                    glBindBuffer(GL_ARRAY_BUFFER, pm.vbo);
                    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, prop_stride_,
                                          reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, pos)));
                    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, prop_stride_,
                                          reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, uv)));
                    if (merge)
                        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, prop_stride_,
                                              reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, normal)));
                    bound_model = in.model_index;
                }
                glBindBuffer(GL_ARRAY_BUFFER, in.color_vbo);
                glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, 4, nullptr);
                memcpy(model.m, in.model, sizeof model.m);
                const uint32_t ii = list[k];
                if (pstate_ && ii < pstate_n_ && !pstate_[ii].xf.identity())  // task 24: moved with its entity
                    model = rmath::mul(xf_matrix(pstate_[ii].xf), model);
                mvp = rmath::mul(vp, model);
                inst_ready = true;
            }
            const bool tinted = textured && !fading && (m.flags & vmapfmt::MAT_TINTED) && prog_[set_][kVcolTint].id;
            const Colours col = colours(m, paint);
            const int own = textured ? prop_program(m, col, fading, is_alpha) : -1;  // v0.66.4 for the material's own keys
            int pi = tinted ? kVcolTint : own >= 0 ? own : fading ? kVcolFade : is_alpha ? kVcolBaseAlpha : kVcolBase;
            const int with = in_light && !(m.flags & vmapfmt::MAT_UNLIT) ? prop_flash_program(pi) : -1;  // v0.64.0 (draw_flashlight leaves these out)
            const bool flash = with >= 0;
            if (flash) pi = with;
            const Program& p = prog_[set_][pi];
            if (&p != cur) {
                glUseProgram(p.id);
                cur = &p;
                ++s.program_switches;
                if (!ready_[pi]) prepare(pi, p);
            }
            if (textured && fog_state_[pi] != m.fog) set_fog(pi, p, m.fog);
            if (pass == Pass::Translucent) blend(adds, !textured ? kOver : m.flags & vmapfmt::MAT_MOD2X ? kDoubling : m.look & vlampfmt::kAdds ? kAdding : kOver);
            if (mvp_for != cur) {
                glUniformMatrix4fv(p.mvp, 1, GL_FALSE, mvp.m);
                if (p.model != -1) glUniformMatrix4fv(p.model, 1, GL_FALSE, model.m);
                mvp_for = cur;
                mvp_state_[pi] = kStale;
            }
            const unsigned t = textured ? tex.get(m.picture) : tex.white();
            if (t != bound) {
                glBindTexture(GL_TEXTURE_2D, t);
                bound = t;
                ++s.texture_binds;
            }
            if (textured) set_colours(pi, p, m, col);
            else set_vec4(pi, p.color, m.color, &UniformCache::color, &UniformCache::has_color);
            if (p.fade != -1) set_fade(pi, p, fading ? fade : 1.f, (m.flags & vmapfmt::MAT_ALPHA_MASK) ? 0.f : 1.f);
            if (p.cut != -1) set_cut(pi, p, m.cut);
            if (tinted) set_vec4(pi, p.tint, m.tint, &UniformCache::tint, &UniformCache::has_tint);
            if (p.tex2 != -1) {  // the palette (v0.66.4: the glow's mask, the second picture)
                const bool has = tinted || m.kind == Kind::UnlitTwo || (m.look & vlampfmt::kGlowMask);
                const unsigned t2 = has ? tex.get(m.texture2) : tex.white();
                if (t2 != bound2) {
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, t2);
                    glActiveTexture(GL_TEXTURE0);
                    bound2 = t2;
                    ++s.texture_binds;
                }
            }
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
            ++s.draws;
            ++s.prop_draws;
            s.flash_merged += flash;
            s.triangles += dr.index_count / 3;
            s.prop_triangles += dr.index_count / 3;
        }
    }
    // Back to the world's state: its index buffer and all five attributes (uMVP: mvp_state_).
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    if (pass == Pass::Translucent) blend(adds, kOver);
}

void WorldRenderer::draw_flashlight(const TextureCache& tex, const rmath::Mat4& vp, const float fog[3], DrawStats& s) {
    const Flashlight* fl = g_flashlight;
    if (!flash_lit_ || !fl || flash_cine_) return;  // (draw() set flash_lit_ and the in-light flags this frame)
    const float pos4[4] = {fl->pos[0], fl->pos[1], fl->pos[2], fl->far_z};
    float fog_u[12];
    rmath::fog_uniforms(vp, fog, fog_u);
    for (Program& f : flashp_) {
        if (!f.id) continue;
        glUseProgram(f.id);
        glUniformMatrix4fv(f.flash_vp, 1, GL_FALSE, fl->vp.m);
        glUniform4fv(f.flash_pos, 1, pos4);
        if (f.atten != -1) glUniform4f(f.atten, Flashlight::kConstant, Flashlight::kLinear, Flashlight::kQuadratic, Flashlight::kScale);
        if (f.fog != -1) glUniform4fv(f.fog, 3, fog_u);
        glUniform1i(f.tex, 0);
        glUniform1i(f.tex2, 1);
        glUniform1i(f.cookie, 5);
        glUniform1f(f.blend2, 0.f);
    }
    float blend2[3] = {0.f, 0.f, 0.f};  // what each program's uBlend2 holds
    struct Held { float tone[4], uv[4], cut; };
    Held held[3];  // v0.66.4 and its uTone, uUv, uCut
    memset(held, 0xFF, sizeof held);  // (not a number: equal to nothing)
    // The program for a material in this pass: 2 painted by its picture's alpha, 1 cut out, 0 all others.
    auto slot_of = [&](const MatInfo& m, const Colours& c) {
        if (m.flags & vmapfmt::MAT_ALPHATEST) return 1;
        return m.kind == Kind::Painted && c.any && flashp_[2].id ? 2 : 0;
    };
    auto colour = [&](const Program& p, int slot, const MatInfo& m, const Colours& c) {
        float t[4] = {c.shown[0], c.shown[1], c.shown[2], 0.f};
        if (slot == 2)
            for (int k = 0; k < 3; ++k) t[k] = tone::light(c.raw[k]) - 1.f;
        Held& h = held[slot];
        if (p.flash_tone != -1 && memcmp(h.tone, t, sizeof t) != 0) {
            glUniform4fv(p.flash_tone, 1, t);
            memcpy(h.tone, t, sizeof t);
        }
        if (p.uv != -1 && memcmp(h.uv, m.uv, sizeof h.uv) != 0) {
            glUniform4fv(p.uv, 1, m.uv);
            memcpy(h.uv, m.uv, sizeof h.uv);
        }
        if (p.cut != -1 && h.cut != m.cut) {
            glUniform1f(p.cut, m.cut);
            h.cut = m.cut;
        }
    };
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, fl->cookie);
    glActiveTexture(GL_TEXTURE1);  // v0.64.1 the second layer's unit holds a texture throughout
    unsigned bound2 = tex.white();
    glBindTexture(GL_TEXTURE_2D, bound2);
    glActiveTexture(GL_TEXTURE0);
    // v0.64.1 a two-layer blend's second layer and weight (uBlend2) for the draw about to be made.
    auto layer2 = [&](const Program& p, int slot, const MatInfo& m) {
        const bool two = (m.flags & vmapfmt::MAT_BLEND2) && m.texture2 != vmapfmt::kNone;
        const float want = two ? 1.f : 0.f;
        if (blend2[slot] != want) {
            glUniform1f(p.blend2, want);
            blend2[slot] = want;
        }
        if (two && tex.get(m.texture2) != bound2) {
            bound2 = tex.get(m.texture2);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, bound2);
            glActiveTexture(GL_TEXTURE0);
            ++s.texture_binds;
        }
    };
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);
    const rmath::Mat4 ident = rmath::identity();
    const Program* cur = nullptr;
    unsigned bound = 0;
    auto use = [&](const Program& p) {
        if (&p == cur) return;
        glUseProgram(p.id);
        cur = &p;
        ++s.program_switches;
    };
    auto bind = [&](unsigned t) {
        if (t == bound) return;
        glBindTexture(GL_TEXTURE_2D, t);
        bound = t;
        ++s.texture_binds;
    };
    // The world's chunks in the light's frustum. v0.64.0: less the draws the opaque pass lit
    // itself (flash_program: the same choice draw_pass made).
    for (uint32_t k = 0; k < visible_count_; ++k) {
        if (!vis_lit_[k]) continue;
        const uint32_t c = visible_[k];
        const ChunkInfo& ch = chunks_[c];
        const ent::Xf* off = chunk_xf(c);
        const rmath::Mat4 model = off ? xf_matrix(*off) : ident;
        const rmath::Mat4 mvp = off ? rmath::mul(vp, model) : vp;
        bool pointers_set = false;
        const Program* mats_for[3] = {nullptr, nullptr, nullptr};
        for (uint32_t d = 0; d < ch.draw_count; ++d) {
            const DrawInfo& dr = draws_[ch.first_draw + d];
            if (left_out(dr.material)) continue;  // v0.65.0
            const MatInfo& m = mats_[dr.material];
            if (m.flags & (vmapfmt::MAT_TRANSLUCENT | vmapfmt::MAT_UNLIT)) continue;  // v0.64.1 unlit: no flashlight
            if (flash_merge_ && flash_program(pick(c, dr, m, ShadeMode::Textured)) >= 0 &&
                !((tweaks_.skip & SKIP_PROPS) && dr.lightmap == vmapfmt::kVertexColor))
                continue;
            const Colours col = colours(m, 0);
            const int slot = slot_of(m, col);
            if (!pointers_set) {
                glBindBuffer(GL_ARRAY_BUFFER, ch.vbo);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex), reinterpret_cast<void*>(offsetof(vmapfmt::Vertex, pos)));
                glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(vmapfmt::Vertex), reinterpret_cast<void*>(offsetof(vmapfmt::Vertex, uv)));
                glVertexAttribPointer(2, 4, GL_BYTE, GL_TRUE, sizeof(vmapfmt::Vertex), reinterpret_cast<void*>(offsetof(vmapfmt::Vertex, normal)));
                pointers_set = true;
            }
            const Program& p = flashp_[slot];
            use(p);
            if (mats_for[slot] != &p) {
                glUniformMatrix4fv(p.mvp, 1, GL_FALSE, mvp.m);
                glUniformMatrix4fv(p.model, 1, GL_FALSE, model.m);
                mats_for[slot] = &p;
            }
            bind(tex.get(m.picture));
            layer2(p, slot, m);
            colour(p, slot, m, col);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
            ++s.draws;
            s.triangles += dr.index_count / 3;
        }
    }
    // The props in it, by their normals (v12; a v11 map's props have none and are not lit:
    // reconvert the map).
    if (pvis_count_ && !(tweaks_.skip & SKIP_PROPS) && prop_normals_) {
        glDisableVertexAttribArray(3);
        glDisableVertexAttribArray(4);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prop_ibo_);
        uint32_t bound_model = 0xFFFFFFFFu;
        for (uint32_t k = 0; k < pvis_count_; ++k) {
            if (!pvis_lit_[k]) continue;
            const uint32_t ii = pvis_[k];
            const PropInstInfo& in = pinst_[ii];
            const ent::Xf* off = pstate_ && ii < pstate_n_ && !pstate_[ii].xf.identity() ? &pstate_[ii].xf : nullptr;
            const PropModelInfo& pm = pmodels_[in.model_index];
            rmath::Mat4 model;
            memcpy(model.m, in.model, sizeof model.m);
            if (off) model = rmath::mul(xf_matrix(*off), model);
            const rmath::Mat4 mvp = rmath::mul(vp, model);
            const Program* mats_for[3] = {nullptr, nullptr, nullptr};
            const uint32_t paint = prop_paint(ii);
            for (uint32_t d = 0; d < pm.draw_count; ++d) {
                const DrawInfo& dr = pdraws_[pm.first_draw + d];
                if (left_out(dr.material)) continue;  // v0.65.0
                const MatInfo& m = mats_[dr.material];
                if (m.flags & (vmapfmt::MAT_TRANSLUCENT | vmapfmt::MAT_UNLIT)) continue;
                const bool is_alpha = (m.flags & vmapfmt::MAT_ALPHATEST) != 0;
                const bool tinted = (m.flags & vmapfmt::MAT_TINTED) && prog_[set_][kVcolTint].id;
                const Colours col = colours(m, paint);
                if (flash_merge_) {  // v0.64.0 lit in draw_props already
                    const int own = prop_program(m, col, false, is_alpha);
                    if (prop_flash_program(tinted ? kVcolTint : own >= 0 ? own : is_alpha ? kVcolBaseAlpha : kVcolBase) >= 0) continue;
                }
                const int slot = slot_of(m, col);
                if (in.model_index != bound_model) {
                    glBindBuffer(GL_ARRAY_BUFFER, pm.vbo);
                    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, prop_stride_, reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, pos)));
                    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, prop_stride_, reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, uv)));
                    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, prop_stride_, reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, normal)));
                    bound_model = in.model_index;
                }
                const Program& p = flashp_[slot];
                use(p);
                if (mats_for[slot] != &p) {
                    glUniformMatrix4fv(p.mvp, 1, GL_FALSE, mvp.m);
                    glUniformMatrix4fv(p.model, 1, GL_FALSE, model.m);
                    mats_for[slot] = &p;
                }
                bind(tex.get(m.picture));
                layer2(p, slot, m);
                colour(p, slot, m, col);
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                               reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
                ++s.draws;
                s.triangles += dr.index_count / 3;
            }
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
        glEnableVertexAttribArray(3);
        glEnableVertexAttribArray(4);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void WorldRenderer::draw_glows(const rmath::Mat4& vp, DrawStats& s) {
    if (!glow_.id || !pstate_ || !pinst_count_) return;
    if (pglows_ && *pglows_ == 0) return;  // v0.63.4 nothing glows: no look at every state
    const uint32_t n = pinst_count_ < pstate_n_ ? pinst_count_ : pstate_n_;
    bool any = false;
    for (uint32_t i = 0; i < n && !any; ++i) any = pstate_[i].glow;
    if (!any) return;
    // The shape (an outline of the silhouette, through walls) is what the game shows. [Obs]
    // v0.66.0 each in its own colour (PropState::glow, by the rules of docs/SPEC_use.md).
    uint32_t colour = 0;
    glUseProgram(glow_.id);
    for (int a = 1; a <= 4; ++a) glDisableVertexAttribArray(a);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prop_ibo_);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0xFF);
    // Pass 0 marks the silhouettes; pass 1 draws them shifted a few pixels in 8 directions
    // where nothing was marked, which leaves a ring round each.
    const float px = 2.f * 2.f / 960.f, py = 2.f * 2.f / 544.f;
    const float offs[9][2] = {{0, 0}, {px, 0}, {-px, 0}, {0, py}, {0, -py}, {px, py}, {-px, py}, {px, -py}, {-px, -py}};
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glStencilFunc(GL_ALWAYS, 1, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        } else {
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        }
        uint32_t bound_model = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < n; ++i) {
            if (!pstate_[i].glow) continue;
            const PropInstInfo& in = pinst_[i];
            const PropModelInfo& pm = pmodels_[in.model_index];
            if (pass == 1 && pstate_[i].glow != colour) {
                colour = pstate_[i].glow;
                const float rgb[4] = {static_cast<float>(colour & 255u) / 255.f, static_cast<float>(colour >> 8 & 255u) / 255.f,
                                      static_cast<float>(colour >> 16 & 255u) / 255.f, 1.f};
                glUniform4fv(glow_.color, 1, rgb);
            }
            if (in.model_index != bound_model) {
                glBindBuffer(GL_ARRAY_BUFFER, pm.vbo);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, prop_stride_,
                                      reinterpret_cast<void*>(offsetof(vmapfmt::PropVertex, pos)));
                bound_model = in.model_index;
            }
            rmath::Mat4 model;
            memcpy(model.m, in.model, sizeof model.m);
            if (!pstate_[i].xf.identity()) model = rmath::mul(xf_matrix(pstate_[i].xf), model);
            const rmath::Mat4 mvp = rmath::mul(vp, model);
            for (int o = pass == 0 ? 0 : 1; o < (pass == 0 ? 1 : 9); ++o) {
                rmath::Mat4 shift = rmath::identity();  // clip x += dx * w moves dx in NDC
                shift.m[12] = offs[o][0];
                shift.m[13] = offs[o][1];
                const rmath::Mat4 m = rmath::mul(shift, mvp);
                glUniformMatrix4fv(glow_.mvp, 1, GL_FALSE, m.m);
                for (uint32_t d = 0; d < pm.draw_count; ++d) {
                    const DrawInfo& dr = pdraws_[pm.first_draw + d];
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dr.index_count), GL_UNSIGNED_SHORT,
                                   reinterpret_cast<void*>(static_cast<uintptr_t>(dr.first_index) * sizeof(uint16_t)));
                    ++s.draws;
                }
            }
        }
    }
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    for (int a = 1; a <= 4; ++a) glEnableVertexAttribArray(a);
}

const char* WorldRenderer::part_name(int k) {
    static const char* const kNames[kPartCount] = {"chunks", "prop-cull", "prop-sort", "setup", "opaque",
                                                   "alphatest", "flashlight", "translucent", "glows", "end"};
    return k >= 0 && k < kPartCount ? kNames[k] : "?";
}

void WorldRenderer::take_parts(PartTimes* busy, PartTimes* idle) {
    if (busy) *busy = parts_[0];
    if (idle) *idle = parts_[1];
    parts_[0] = PartTimes();
    parts_[1] = PartTimes();
}

void WorldRenderer::precull_props(const rmath::Frustum& fr, const Frustum4& f4) {
    if (!pcand_) return;
    const uint32_t words = (pinst_count_ + 31) / 32;
    check_prop_bits();
    // v0.63.4 an entity prop or break piece is a candidate only while shown (the loop below skips
    // a hidden one first thing; c1m1 has 1,217 hidden pieces, all looked at every frame before),
    // and one that has not moved stands in the box it spawned in, which the quick look tests as
    // it tests a static prop's. A moved one always takes the full test.
    const bool bits = pshown_ && pmoved_ && pdyn_ && !pbits_off_ && pstate_ && pstate_n_ >= pinst_count_;
    if (pcull_off_ || !pboxes_.ok() || !pdyn_) {
        for (uint32_t w = 0; w < words; ++w) pcand_[w] = bits ? ~pdyn_[w] | pshown_[w] : ~0u;
    } else {
        pboxes_.look(f4, pcand_);  // v0.67.0
        for (uint32_t w = 0; w < words; ++w) {
            const uint32_t keep = pcand_[w], dyn = pdyn_[w];
            pcand_[w] = bits ? (keep & ~dyn) | (dyn & pshown_[w] & (pmoved_[w] | keep)) : keep | dyn;
        }
    }
    if (pinst_count_ % 32) pcand_[words - 1] &= (1u << (pinst_count_ % 32)) - 1u;
    check_precull(fr);
}

// v0.63.4 the entities' prop bits against their states: on the first frame of a map and every
// 300th after. If one differs (a change the entities did not note), the bits are not used again
// on this map.
void WorldRenderer::check_prop_bits() {
    if (!pshown_ || !pmoved_ || !pstate_ || pbits_off_ || pbits_frames_++ % 300 != 0) return;
    const uint32_t n = pinst_count_ < pstate_n_ ? pinst_count_ : pstate_n_;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t bit = 1u << (i % 32);
        const bool shown = (pshown_[i / 32] & bit) != 0, moved = (pmoved_[i / 32] & bit) != 0;
        if (shown == pstate_[i].visible && moved == !pstate_[i].xf.identity()) continue;
        LOGI("props: instance %u is %s and %s, its bits say %s and %s: the bits are not used on this map", i,
             pstate_[i].visible ? "shown" : "hidden", pstate_[i].xf.identity() ? "unmoved" : "moved", shown ? "shown" : "hidden",
             moved ? "moved" : "unmoved");
        pbits_off_ = true;
        return;
    }
}

// The first frames of a map, now and then: everything the quick look dropped must fail the full
// frustum test and be an instance no entity touches, in its default state.
void WorldRenderer::check_precull(const rmath::Frustum& fr) {
    if (pcull_off_ || pcull_checks_ >= 12 || pcull_frames_++ % 30 != 0) return;
    ++pcull_checks_;
    uint32_t wrong = 0, dropped = 0;
    for (uint32_t i = 0; i < pinst_count_; ++i) {
        if (pcand_[i / 32] & (1u << (i % 32))) continue;
        ++dropped;
        // v0.63.4 dropped right if the loop would drop it too: hidden, or outside the frustum
        // where it stands.
        const PropInstInfo& in = pinst_[i];
        const bool has_state = pstate_ && i < pstate_n_;
        if (has_state && !pstate_[i].visible) continue;
        const ent::Xf* off = has_state && !pstate_[i].xf.identity() ? &pstate_[i].xf : nullptr;
        float mn[3], mx[3];
        xf_box(off, in.mn, in.mx, mn, mx);
        const bool bad = !rmath::aabb_outside(fr, mn, mx);
        if (bad && wrong++ == 0) LOGI("props: the quick frustum look dropped instance %u, which the full test keeps", i);
    }
    pcull_skipped_ += dropped;
    if (wrong) {
        LOGI("props: quick frustum look wrong on %u instances: off for this map (every instance takes the full test)", wrong);
        pcull_off_ = true;
    } else if (pcull_checks_ == 12) {
        LOGI("props: quick frustum look (%s) checked on 12 frames against the full test: right on all, %u of %u instances a frame "
             "left out on average", PROP_CULL_NEON ? "NEON" : "scalar", pcull_skipped_ / 12, pinst_count_);
    }
}

// v1.1.0 The looks over the chunks and over the props, each a part of them (chunks; words of 32 instances) with its own
// stretch of the lists, so that the job workers can do them at the same time; joined afterwards in the same order as one
// look over all of them gives.
void WorldRenderer::cull_chunks(const CullView& v, CullPart& p) {
    for (uint32_t c = p.from; c < p.to; ++c) {
        const ChunkInfo& ch = chunks_[c];
        // Task 24: hidden brush models are skipped, moved ones tested where they are now.
        if (ch.model >= 0 && mstate_ && static_cast<uint32_t>(ch.model) < mstate_n_ && !mstate_[ch.model].visible) continue;
        float mn[3], mx[3];
        xf_box(chunk_xf(c), ch.mn, ch.mx, mn, mx);
        if (box_outside(*v.f4, mn, mx)) continue;
        if (!vmapfmt::vis_chunk_visible(vis_, ch.vis, v.pvs)) { ++p.pvs_culled; continue; }
        float d2 = 0;
        for (int a = 0; a < 3; ++a) {
            const float e = v.eye[a] < mn[a] ? mn[a] - v.eye[a] : (v.eye[a] > mx[a] ? v.eye[a] - mx[a] : 0.f);
            d2 += e * e;
        }
        if (v.far > 0 && d2 > v.far * v.far) continue;  // wholly beyond the far clip
        // v0.62.8 [SDK] C_FuncAreaPortalWindow::GetDistanceBlend: the distance from the eye to
        // the window's box (0 inside; times the FOV distance factor, 1 at the default FOV, and
        // there is no zoom), RemapValClamped onto TranslucencyLimit..1. A blend of 0 draws
        // nothing.
        calpha_[c] = 1.f;
        if (ch.model >= 0 && mstate_ && static_cast<uint32_t>(ch.model) < mstate_n_ && mstate_[ch.model].window) {
            const ent::ModelState& ms = mstate_[ch.model];
            float w2 = 0;
            for (int a = 0; a < 3; ++a) {
                const float e = v.eye[a] < ms.box_mn[a] ? ms.box_mn[a] - v.eye[a] : (v.eye[a] > ms.box_mx[a] ? v.eye[a] - ms.box_mx[a] : 0.f);
                w2 += e * e;
            }
            const float dist = sqrtf(w2);
            float t;
            if (ms.fade_end == ms.fade_start) t = dist >= ms.fade_end ? 1.f : 0.f;
            else t = fminf(fmaxf((dist - ms.fade_start) / (ms.fade_end - ms.fade_start), 0.f), 1.f);
            const float blend = ms.fade_limit + (1.f - ms.fade_limit) * t;
            if (blend <= 0.f) continue;
            calpha_[c] = blend;
            if (blend < 1.f) ++p.fading;
        }
        visible_dist_[p.from + p.count] = d2;
        visible_[p.from + p.count++] = c;
    }
}

void WorldRenderer::cull_props(const CullView& v, CullPart& p) {
    const uint32_t w0 = p.from * 32;
    // v0.63.3: the candidates in instance order, so everything below runs as it did on every one.
    for (uint32_t w = p.from; w < p.to; ++w)
    for (uint32_t bits = pcand_ ? pcand_[w] : ~0u; bits; bits &= bits - 1) {
        const uint32_t i = w * 32 + static_cast<uint32_t>(__builtin_ctz(bits));
        if (i >= pinst_count_) break;
        ++p.looked;
        const PropInstInfo& in = pinst_[i];
        // Task 24: entity props can be hidden or moved (then their spawn clusters no longer
        // apply, so only the frustum culls them).
        const ent::Xf* off = nullptr;
        if (pstate_ && i < pstate_n_) {
            if (!pstate_[i].visible) continue;
            if (!pstate_[i].xf.identity()) off = &pstate_[i].xf;
        }
        float mn[3], mx[3];
        xf_box(off, in.mn, in.mx, mn, mx);
        if (box_outside(*v.f4, mn, mx)) continue;
        float d2 = 0;
        for (int a = 0; a < 3; ++a) {
            const float e = v.eye[a] < mn[a] ? mn[a] - v.eye[a] : (v.eye[a] > mx[a] ? v.eye[a] - mx[a] : 0.f);
            d2 += e * e;
        }
        if (v.far > 0 && d2 > v.far * v.far) continue;
        if (!off && !vmapfmt::vis_clusters_visible(vis_, in.first_cluster, in.cluster_count, v.pvs)) { ++p.pvs_culled; continue; }
        // 0.55.12: [Bin] the client leaf system's fades (render/prop_fade.h): the distance fade,
        // then the screen-size fade with the level's range and with the view's (cpu_level "2":
        // 0, 0, which returns before measuring anything, so it is not called); the render alpha
        // (break pieces fading out: below 1) times the fade, as a byte. 0 is not drawn; under
        // 255 is drawn blended in the translucent pass.
        float fade = propfade::distance(d2, pf_fov_sq_, in.fade, v.zfar_sq);
        if (fade > 0.f && level_fade_min_ > 0.f && in.fade.scale > 0.f)
            fade = propfade::screen(fade, propfade::sphere_pixels(*v.vp, pf_up_, pf_viewport_h_, mn, mx), in.fade.scale, level_fade_min_,
                                    level_fade_max_);
        // The render alpha: a static prop's alpha modulation (0.55.13), times a break piece's
        // fade-out.
        const float render_alpha = static_cast<float>(vmapfmt::prop_render_alpha(in.flags)) * (pstate_ && i < pstate_n_ ? pstate_[i].alpha : 1.f);
        const int ab = propfade::alpha(render_alpha, fade);
        if (ab <= 0) {
            if (fade < 1.f) ++p.faded_out;
            continue;
        }
        palpha_[i] = static_cast<float>(ab) / 255.f;
        const bool fading = ab < 255;
        if (fading && fade < 1.f) ++p.fading;
        if (!fading) pvis_[w0 + p.count++] = (in.model_index << 16) | i;
        if ((in.flags & vmapfmt::PROP_TRANSLUCENT) || fading) {
            ptrans_dist_[w0 + p.trans] = d2;
            ptrans_[w0 + p.trans++] = i;
        }
    }
}

void WorldRenderer::cull(const CullView& v, bool props, uint32_t n, uint32_t least) {
    cull_view_ = &v;
    cull_props_ = props;
    cull_parts_ = jobs_ && n >= least * 2 ? (n / least < kCullParts ? n / least : kCullParts) : 1;
    for (uint32_t k = 0; k < cull_parts_; ++k) {
        cull_part_[k] = CullPart();
        cull_part_[k].from = n * k / cull_parts_;
        cull_part_[k].to = n * (k + 1) / cull_parts_;
    }
    const plat::Jobs::Fn one = [](void* ctx, int i, int) {
        WorldRenderer& w = *static_cast<WorldRenderer*>(ctx);
        if (w.cull_props_) w.cull_props(*w.cull_view_, w.cull_part_[i]);
        else w.cull_chunks(*w.cull_view_, w.cull_part_[i]);
    };
    if (cull_parts_ > 1) jobs_->parallel_for(static_cast<int>(cull_parts_), one, this);
    else one(this, 0, 0);
}

#ifdef L4D2VITA_ONLINE_TEST
// Test programs, every tenth frame: the joined lists against one look over everything by this thread alone.
void WorldRenderer::check_cull(const CullView& v) {
    static uint32_t frame = 0, looks = 0, wrong = 0, shared = 0;
    static std::vector<uint32_t> list[3];
    static std::vector<float> num[4];
    if (frame++ % 10) return;
    shared += cull_parts_ > 1;
    list[0].assign(visible_, visible_ + visible_count_), num[0].assign(visible_dist_, visible_dist_ + visible_count_);
    list[1].assign(pvis_, pvis_ + pvis_count_);
    list[2].assign(ptrans_, ptrans_ + ptrans_count_), num[1].assign(ptrans_dist_, ptrans_dist_ + ptrans_count_);
    for (uint32_t c : list[0]) num[2].push_back(calpha_[c]);
    for (uint32_t p : list[1]) num[3].push_back(palpha_[p & 0xffffu]);
    for (uint32_t p : list[2]) num[3].push_back(palpha_[p]);
    plat::Jobs* const j = jobs_;
    jobs_ = nullptr;
    cull(v, true, (pinst_count_ + 31) / 32, 12);
    const CullPart p = cull_part_[0];
    bool same = p.count == list[1].size() && p.trans == list[2].size() && !memcmp(pvis_, list[1].data(), p.count * sizeof pvis_[0]) &&
                !memcmp(ptrans_, list[2].data(), p.trans * sizeof ptrans_[0]) && !memcmp(ptrans_dist_, num[1].data(), p.trans * sizeof ptrans_dist_[0]);
    size_t k = 0;
    for (uint32_t i : list[1]) same = same && palpha_[i & 0xffffu] == num[3][k++];
    for (uint32_t i : list[2]) same = same && palpha_[i] == num[3][k++];
    cull(v, false, chunk_count_, 96);
    const CullPart c = cull_part_[0];
    // (the frame's list is sorted by distance by now: the same sort here)
    if (tweaks_.front_to_back)
        for (uint32_t i = 1; i < c.count; ++i)
            for (uint32_t q = i; q > 0 && visible_dist_[q - 1] > visible_dist_[q]; --q) {
                std::swap(visible_[q], visible_[q - 1]);
                std::swap(visible_dist_[q], visible_dist_[q - 1]);
            }
    same = same && c.count == list[0].size() && !memcmp(visible_, list[0].data(), c.count * sizeof visible_[0]) &&
           !memcmp(visible_dist_, num[0].data(), c.count * sizeof visible_dist_[0]);
    k = 0;
    for (uint32_t i : list[0]) same = same && calpha_[i] == num[2][k++];
    jobs_ = j;
    for (auto& n : num) n.clear();
    wrong += !same;
    if (++looks % 60 == 0 || !same)
        LOGI("cull check: %u looks (%u with the props shared), %u differ; now %u chunks, %u props, %u blended", unsigned(looks), unsigned(shared),
             unsigned(wrong), unsigned(visible_count_), unsigned(pvis_count_), unsigned(ptrans_count_));
}
#endif

void WorldRenderer::draw(const rmath::Mat4& vp, const float eye[3], ShadeMode mode, const TextureCache& tex, DrawStats* st) {
    DrawStats s;
    s.chunks_total = chunk_count_;
    const bool gpu_idle = gpu_idle_next_;
    gpu_idle_next_ = false;
    if (!vbo_ || (tweaks_.skip & SKIP_WORLD)) { if (st) *st = s; return; }
    // 0.55.10: the part timers (part_name). Each mark closes the running part.
    float part_ms[kPartCount] = {};
    uint32_t part_draws[kPartCount] = {};
    uint64_t part_t = plat::now_us();
    uint32_t part_d = 0;
    auto mark = [&](int k) {
        const uint64_t n = plat::now_us();
        part_ms[k] += static_cast<float>(n - part_t) / 1000.f;
        part_t = n;
        part_draws[k] += s.draws - part_d;
        part_d = s.draws;
    };
    const rmath::Frustum fr = rmath::frustum_from(vp);
    const Frustum4 f4 = prepare4(fr);  // v0.64.1 the planes' signs once a frame (prop_cull.h)

    // Visible chunks, optionally sorted front to back by the distance from the eye to the
    // nearest point of each chunk's box (translucent draws walk the list backwards).
    visible_count_ = 0;
    fading_chunks_ = 0;
    const float far = far_z(0.f);
    // PVS: the camera's cluster and its row (decompressed only when the cluster changes). No
    // cluster (outside the world or in solid): everything is potentially visible, as in the
    // engine.
    const uint8_t* pvs = nullptr;
    if (tweaks_.pvs && vis_.vis_nodes && pvs_bits_) {
        const int cl = vmapfmt::vis_cluster(vis_, eye);
        s.view_cluster = cl;
        if (cl != pvs_cluster_) pvs_cluster_ = vmapfmt::vis_pvs_row(vis_, cl, pvs_bits_) ? cl : -1;
        if (pvs_cluster_ >= 0) pvs = pvs_bits_;
    }
    CullView cv;
    cv.vp = &vp;
    cv.f4 = &f4;
    cv.eye = eye;
    cv.pvs = pvs;
    cv.far = far;
    cull(cv, false, chunk_count_, 96);
    for (uint32_t k = 0; k < cull_parts_; ++k) {
        const CullPart& p = cull_part_[k];
        if (p.from != visible_count_ && p.count) {
            memmove(visible_ + visible_count_, visible_ + p.from, p.count * sizeof visible_[0]);
            memmove(visible_dist_ + visible_count_, visible_dist_ + p.from, p.count * sizeof visible_dist_[0]);
        }
        visible_count_ += p.count;
        s.chunks_pvs_culled += p.pvs_culled;
        fading_chunks_ += p.fading;
    }
    if (tweaks_.front_to_back)
        for (uint32_t i = 1; i < visible_count_; ++i) {  // insertion sort: tens of chunks
            const uint32_t c = visible_[i];
            const float d = visible_dist_[i];
            uint32_t j = i;
            for (; j > 0 && visible_dist_[j - 1] > d; --j) {
                visible_[j] = visible_[j - 1];
                visible_dist_[j] = visible_dist_[j - 1];
            }
            visible_[j] = c;
            visible_dist_[j] = d;
        }
    s.chunks_drawn = visible_count_;
    mark(kPartChunks);

    // Visible prop instances: frustum, far clip, PVS. Sorted by model so each model's vertex
    // buffer is bound once; the translucent ones also far to near.
    s.props_total = pinst_count_;
    pvis_count_ = ptrans_count_ = 0;
    const float zfar_view = propfade::zfar(fog_.far_z);  // the view's zFar ([Bin]; the fog farz, else the extents)
    const float zfar_sq = zfar_view * zfar_view;
    precull_props(fr, f4);
    uint32_t looked = 0;
    cv.zfar_sq = zfar_sq;
    cull(cv, true, (pinst_count_ + 31) / 32, 12);
    for (uint32_t k = 0; k < cull_parts_; ++k) {
        const CullPart& p = cull_part_[k];
        const uint32_t at = p.from * 32;
        if (p.count && at != pvis_count_) memmove(pvis_ + pvis_count_, pvis_ + at, p.count * sizeof pvis_[0]);
        if (p.trans && at != ptrans_count_) {
            memmove(ptrans_ + ptrans_count_, ptrans_ + at, p.trans * sizeof ptrans_[0]);
            memmove(ptrans_dist_ + ptrans_count_, ptrans_dist_ + at, p.trans * sizeof ptrans_dist_[0]);
        }
        pvis_count_ += p.count;
        ptrans_count_ += p.trans;
        looked += p.looked;
        s.props_pvs_culled += p.pvs_culled;
        s.props_faded_out += p.faded_out;
        s.props_fading += p.fading;
    }
    props_looked_ = looked;
#ifdef L4D2VITA_ONLINE_TEST
    check_cull(cv);
#endif
    mark(kPartPropCull);
    if (pvis_count_) {
        qsort(pvis_, pvis_count_, sizeof(uint32_t), [](const void* a, const void* b) {
            const uint32_t x = *static_cast<const uint32_t*>(a), y = *static_cast<const uint32_t*>(b);
            return x < y ? -1 : x > y ? 1 : 0;
        });
        for (uint32_t k = 0; k < pvis_count_; ++k) pvis_[k] &= 0xFFFFu;
    }
    for (uint32_t i = 1; i < ptrans_count_; ++i) {  // far to near (insertion sort: few)
        const uint32_t c = ptrans_[i];
        const float d = ptrans_dist_[i];
        uint32_t j = i;
        for (; j > 0 && ptrans_dist_[j - 1] < d; --j) {
            ptrans_[j] = ptrans_[j - 1];
            ptrans_dist_[j] = ptrans_dist_[j - 1];
        }
        ptrans_[j] = c;
        ptrans_dist_[j] = d;
    }
    s.props_drawn = pvis_count_;
    if (g_lamp_light) g_lamp_light->seen(visible_, visible_count_, pvis_, pvis_count_, ptrans_, ptrans_count_);  // v0.66.4
    mark(kPartPropSort);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);

    // Per-frame uniforms.
    const rmath::Vec3 light = rmath::normalize({0.35f, 0.55f, 0.75f});
    const bool fog_on = have_fog_ && fog_.enabled && tweaks_.fog && mode == ShadeMode::Textured;
    set_ = fog_on ? 1 : 0;
    float fog[3], fog_u[12];
    rmath::fog_params(fog_on, fog_.start, fog_.end, fog_.max_density, fog);
    rmath::fog_uniforms(vp, fog, fog_u);
    // v0.66.0 the light on a held survivor takes the flashlight's place, lit in the surfaces' own
    // passes or not at all.
    const Flashlight* fl = g_flashlight;
    flash_cine_ = mode == ShadeMode::Textured && fl && fl->lit() && fl->cinematic && have_cine_;
    const bool other_light = fl && fl->cinematic && !flash_cine_;
    // v0.66.4 each program hears of it when it is first used in the frame (prepare).
    frame_.light[0] = light.x, frame_.light[1] = light.y, frame_.light[2] = light.z;
    frame_.mode = static_cast<float>(mode);
    memcpy(frame_.eye, eye, sizeof frame_.eye);
    memcpy(frame_.fog_u, fog_u, sizeof frame_.fog_u);
    float fog_rgb[3];
    shown_fog(fog_rgb);
    for (int k = 0; k < 3; ++k) frame_.fog_rgb[k] = fog_rgb[k];
    memset(ready_, 0, sizeof ready_);
    // v0.64.0 the flashlight this frame: the visible chunks and props its frustum reaches (as the
    // added pass tested them), and the same-pass programs' light.
    flash_lit_ = mode == ShadeMode::Textured && fl && fl->lit() && !other_light && flashp_[0].id && flashp_[1].id && vis_lit_ &&
                 (pvis_lit_ || !pinst_count_);
    flash_cine_ = flash_cine_ && flash_lit_;
    flash_merge_ = flash_lit_ && (flash_cine_ || (have_flash_merge_ && !tweaks_.flash_two_pass));
    if (flash_lit_) {
        const rmath::Frustum lf = rmath::frustum_from(fl->vp);
        for (uint32_t k = 0; k < visible_count_; ++k) {
            const uint32_t c = visible_[k];
            float mn[3], mx[3];
            xf_box(chunk_xf(c), chunks_[c].mn, chunks_[c].mx, mn, mx);
            vis_lit_[k] = !rmath::aabb_outside(lf, mn, mx);
        }
        for (uint32_t k = 0; k < pvis_count_; ++k) {
            const uint32_t ii = pvis_[k];
            const PropInstInfo& in = pinst_[ii];
            const ent::Xf* off = pstate_ && ii < pstate_n_ && !pstate_[ii].xf.identity() ? &pstate_[ii].xf : nullptr;
            float mn[3], mx[3];
            xf_box(off, in.mn, in.mx, mn, mx);
            pvis_lit_[k] = !rmath::aabb_outside(lf, mn, mx);
        }
    }
    if (flash_merge_) {
        // The cookie's [SDK] (0.5, -0.5) scale and 0.5 offset (texture v runs down) after the
        // light's projection: x' = 0.5 x + 0.5 w, y' = -0.5 y + 0.5 w (column-major).
        const rmath::Mat4 bias = {{0.5f, 0.f, 0.f, 0.f, 0.f, -0.5f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.5f, 0.5f, 0.f, 1.f}};
        frame_.flash_tex = rmath::mul(bias, fl->vp);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, fl->cookie);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    mark(kPartSetup);

    // PowerVR order: opaque, then alpha-tested (punch-through), then blended.
    draw_pass(Pass::Opaque, mode, tex, vp, s);
    draw_props(Pass::Opaque, mode, tex, vp, s);
    mark(kPartOpaque);
    if (!(tweaks_.skip & SKIP_ALPHATEST)) {
        draw_pass(Pass::AlphaTest, mode, tex, vp, s);
        draw_props(Pass::AlphaTest, mode, tex, vp, s);
    }
    mark(kPartAlphaTest);
    if (mode == ShadeMode::Textured) draw_flashlight(tex, vp, fog, s);  // v0.51.1
    mark(kPartFlashlight);
    if (before_blended && mode == ShadeMode::Textured) {  // v0.65.0 the water
        before_blended(vp, eye, fog);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        glActiveTexture(GL_TEXTURE0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
        for (GLuint a = 0; a < 5; ++a) glEnableVertexAttribArray(a);
    }
    if ((any_translucent_ || any_prop_translucent_ || ptrans_count_ || fading_chunks_) && !(tweaks_.skip & SKIP_TRANSLUCENT)) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        draw_pass(Pass::Translucent, mode, tex, vp, s);
        draw_props(Pass::Translucent, mode, tex, vp, s);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    mark(kPartTranslucent);
    if (mode == ShadeMode::Textured || mode == ShadeMode::MaterialLit) draw_glows(vp, s);
    mark(kPartGlows);

    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(4);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
    glDisable(GL_CULL_FACE);
    mark(kPartEnd);
    PartTimes& pt = parts_[gpu_idle ? 1 : 0];
    ++pt.frames;
    pt.props_visited += props_looked_;
    pt.flash_merged += s.flash_merged;
    for (int k = 0; k < kPartCount; ++k) {
        pt.ms[k] += part_ms[k];
        if (part_ms[k] > pt.max_ms[k]) pt.max_ms[k] = part_ms[k];
        pt.draws[k] += part_draws[k];
    }
    if (st) *st = s;
}

bool WorldRenderer::box_in_pvs(const float eye[3], const float mn[3], const float mx[3]) {
    if (!tweaks_.pvs || !vis_.vis_nodes || !pvs_bits_) return true;
    const int cl = vmapfmt::vis_cluster(vis_, eye);
    if (cl != pvs_cluster_) pvs_cluster_ = vmapfmt::vis_pvs_row(vis_, cl, pvs_bits_) ? cl : -1;
    if (pvs_cluster_ < 0) return true;
    return vmapfmt::vis_box_visible(vis_, mn, mx, pvs_bits_);
}

}  // namespace render
