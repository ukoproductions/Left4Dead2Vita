// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "character_renderer.h"
#include "shader_cache.h"

#include "fog_math.h"

#include <algorithm>
#include <initializer_list>
#include <string>

#include "flashlight.h"
#include "tone.h"
#include "infected_tint.h"
#include "vchr_shell.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>
#include <malloc.h>
#include <mutex>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>

#include "../anim/read_ahead.h"
#include "../platform/aside.h"
#include "../platform/heap_trace.h"
#include "../platform/log.h"
#include "../platform/mutex.h"
#include "../platform/timer.h"

namespace render {

namespace {

// Shaders are CG: they must be created as GL_CG_*_SHADER_EXT (plain GL_VERTEX_SHADER makes
// vitaGL treat the source as GLSL, defer compilation to glLinkProgram and fail the link; first
// hardware run of 0.14.0).
// Skinning vertex program. aBones holds bone indices as unnormalised bytes, aWeights the
// weights as normalised bytes (sum 1). The three weighted 3x4 rows are blended first, then
// applied once to the position and normal. v0.50: lit by a light cube ([SDK] the ambient cube:
// the six colours weighted by the squared normal), the map's own light at the model
// (render::ModelLight) or the old fixed light without one; fog as the world's fog set:
// the amount rides in vColor.a and the fragment adds uFogColor * amount.
#define CR_STR2(x) #x
#define CR_STR(x) CR_STR2(x)
const char* kVsHead =
    "void main(\n"
    "    float3 aPosition,\n    float3 aNormal,\n    float2 aTexCoord,\n    float4 aBones,\n    float4 aWeights,\n"
    "    uniform float4x4 uVP,\n    uniform float4 uBones[" CR_STR(384) "],\n    uniform float3 uCube[6],\n    uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION,\n    float4 out vColor : COLOR,\n    float2 out vTex : TEXCOORD0)\n"
    "{\n"
    "    int i0 = int(aBones.x) * 3, i1 = int(aBones.y) * 3, i2 = int(aBones.z) * 3;\n"
    "    float4 r0 = uBones[i0] * aWeights.x + uBones[i1] * aWeights.y + uBones[i2] * aWeights.z;\n"
    "    float4 r1 = uBones[i0 + 1] * aWeights.x + uBones[i1 + 1] * aWeights.y + uBones[i2 + 1] * aWeights.z;\n"
    "    float4 r2 = uBones[i0 + 2] * aWeights.x + uBones[i1 + 2] * aWeights.y + uBones[i2 + 2] * aWeights.z;\n";
const char* kVsTail =  // appended to kVsHead
    "    float4 p = float4(aPosition, 1.0);\n"
    "    float3 wp = float3(dot(r0, p), dot(r1, p), dot(r2, p));\n"
    "    float3 n = normalize(float3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal)));\n"
    "    float3 n2 = n * n;\n"
    "    float3 up = step(float3(0.0, 0.0, 0.0), n);\n"
    "    float3 lit = n2.x * lerp(uCube[1], uCube[0], up.x) + n2.y * lerp(uCube[3], uCube[2], up.y) +\n"
    "                 n2.z * lerp(uCube[5], uCube[4], up.z);\n"
    "    gl_Position = mul(float4(wp, 1.0), uVP);\n"
    "    float f = min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z);\n"
    "    vColor = float4(lit * (1.0 - f), f);\n"
    "    vTex = aTexCoord;\n"
    "}\n";
static_assert(kMaxSkinBones * 3 == 384, "keep the shader array size in sync");

// v0.67.0 uFade, in every program: 1, or the opacity of a body that fades out (set_opacity; v0.66.0 two programs of their
// own, without the flashlight's light).
const char* kFs =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float3 uFogColor, uniform float uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n";

// v0.49: Infected-shader materials (source/shared/infected_tint.h): the tint base's alpha is
// the luminance, its colour the skin mask; uPal (unit 1) the palette, uTint = (skin row v, cloth
// row v, u scale, u offset).
const char* kFsTint =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform sampler2D uPal,\n"
    "            uniform float4 uTint, uniform float3 uFogColor, uniform float uFade) : COLOR\n"
    "{\n    float4 b = tex2D(uTex, vTex);\n    float u = b.a * uTint.z + uTint.w;\n"
    "    float3 s = tex2D(uPal, float2(u, uTint.x)).rgb;\n    float3 c = tex2D(uPal, float2(u, uTint.y)).rgb;\n"
    "    return float4(lerp(c, s, b.g) * vColor.rgb * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n";

// v0.66.6 see-through parts: the picture's alpha counts ([SDK] VertexLitGeneric with $translucent or $additive).
const char* kFsSee =
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float3 uFogColor, uniform float uFade) : COLOR\n"
    "{\n    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), t.a * uFade);\n}\n";

// v0.50.2: the same with the wound cut: the bind-pose position rides in vRef; a fragment
// inside either ellipsoid (uCut rows, cutout::rows) is discarded. [Ours] no ragged edge texture
// ($WOUNDCUTOUTTEXTURE).
#define CR_CUT_HEAD(extra)                                                                                     \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vRef : TEXCOORD1, uniform sampler2D uTex,\n" \
    extra "            uniform float4 uCut[6], uniform float3 uFogColor, uniform float uFade) : COLOR\n"                               \
    "{\n"                                                                                                      \
    "    float3 a = float3(dot(uCut[0].xyz, vRef) + uCut[0].w, dot(uCut[1].xyz, vRef) + uCut[1].w, dot(uCut[2].xyz, vRef) + uCut[2].w);\n" \
    "    float3 b = float3(dot(uCut[3].xyz, vRef) + uCut[3].w, dot(uCut[4].xyz, vRef) + uCut[4].w, dot(uCut[5].xyz, vRef) + uCut[5].w);\n" \
    "    clip(min(dot(a, a), dot(b, b)) - 1.0);\n"
const char* kFsCut =
    CR_CUT_HEAD("")
    "    float4 t = tex2D(uTex, vTex);\n    return float4(t.rgb * vColor.rgb * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n";
const char* kFsTintCut =
    CR_CUT_HEAD("            uniform sampler2D uPal, uniform float4 uTint,\n")
    "    float4 bt = tex2D(uTex, vTex);\n    float u = bt.a * uTint.z + uTint.w;\n"
    "    float3 s = tex2D(uPal, float2(u, uTint.x)).rgb;\n    float3 c = tex2D(uPal, float2(u, uTint.y)).rgb;\n"
    "    return float4(lerp(c, s, bt.g) * vColor.rgb * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n";
#undef CR_CUT_HEAD

// v0.50: the glow outline: skinned with at most kOutlineBones bones (a small uniform block:
// vitaGL copies a program's whole uniform block into frame memory for every draw, and the full
// 128-bone block drawn 9 times per mesh for a rack of guns ran it out, c1m2's gun store), the
// silhouette pushed out along the screen-space normal by uExpand (NDC units), one colour.
constexpr uint32_t kOutlineBones = 64;
const char* kVsOutline =
    "void main(\n"
    "    float3 aPosition,\n    float3 aNormal,\n    float4 aBones,\n    float4 aWeights,\n"
    "    uniform float4x4 uVP,\n    uniform float4 uBones[192],\n    uniform float2 uExpand,\n"
    "    float4 out gl_Position : POSITION)\n"
    "{\n"
    "    int i0 = int(aBones.x) * 3, i1 = int(aBones.y) * 3, i2 = int(aBones.z) * 3;\n"
    "    float4 r0 = uBones[i0] * aWeights.x + uBones[i1] * aWeights.y + uBones[i2] * aWeights.z;\n"
    "    float4 r1 = uBones[i0 + 1] * aWeights.x + uBones[i1 + 1] * aWeights.y + uBones[i2 + 1] * aWeights.z;\n"
    "    float4 r2 = uBones[i0 + 2] * aWeights.x + uBones[i1 + 2] * aWeights.y + uBones[i2 + 2] * aWeights.z;\n"
    "    float4 p = float4(aPosition, 1.0);\n"
    "    float3 wp = float3(dot(r0, p), dot(r1, p), dot(r2, p));\n"
    "    float3 n = float3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal));\n"
    "    float4 c = mul(float4(wp, 1.0), uVP);\n"
    "    float4 cn = mul(float4(wp + n, 1.0), uVP);\n"
    "    float2 d = cn.xy / max(cn.w, 0.01) - c.xy / max(c.w, 0.01);\n"
    "    d = d / max(length(d), 0.000001);\n"
    "    c.xy += d * uExpand * c.w;\n"
    "    gl_Position = c;\n"
    "}\n";
static_assert(kOutlineBones * 3 == 192, "keep the outline shader array size in sync");
// v1.0.6 the survivors have up to 88: the same program with room for them, for them only.
constexpr uint32_t kOutlineBonesMany = 96;
std::string outline_many_source() {
    std::string s = kVsOutline;
    const std::string few = "uBones[" CR_STR(192) "]", many = "uBones[" CR_STR(288) "]";
    s.replace(s.find(few), few.size(), many);
    return s;
}
static_assert(kOutlineBonesMany * 3 == 288, "keep the outline shader array size in sync");
const char* kFsOutline = "float4 main(uniform float4 uColor) : COLOR\n{\n    return uColor;\n}\n";

// v0.51.2 the flashlight's pass over a character (render/flashlight.h, [SDK] DoFlashlight, the
// same terms as the world's pass), added with GL_ONE, GL_ONE after the model's own draw. One
// program for every material: uTint.z = 0 is untinted, an unused cut ellipsoid cuts nothing.
// v0.63.2: the palette samples go through float3 locals. Passed to lerp directly they are half3,
// which with a float weight is "ambiguous call to 'lerp'": it had never compiled.
const char* kVsFlashChar =
    "void main(\n"
    "    float3 aPosition,\n    float3 aNormal,\n    float2 aTexCoord,\n    float4 aBones,\n    float4 aWeights,\n"
    "    uniform float4x4 uVP,\n    uniform float4 uBones[" CR_STR(384) "],\n    uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION,\n    float2 out vTex : TEXCOORD0,\n    float4 out vWorld : TEXCOORD1,\n"
    "    float3 out vNormal : TEXCOORD2,\n    float3 out vRef : TEXCOORD3)\n"
    "{\n"
    "    int i0 = int(aBones.x) * 3, i1 = int(aBones.y) * 3, i2 = int(aBones.z) * 3;\n"
    "    float4 r0 = uBones[i0] * aWeights.x + uBones[i1] * aWeights.y + uBones[i2] * aWeights.z;\n"
    "    float4 r1 = uBones[i0 + 1] * aWeights.x + uBones[i1 + 1] * aWeights.y + uBones[i2 + 1] * aWeights.z;\n"
    "    float4 r2 = uBones[i0 + 2] * aWeights.x + uBones[i1 + 2] * aWeights.y + uBones[i2 + 2] * aWeights.z;\n"
    "    float4 p = float4(aPosition, 1.0);\n"
    "    float3 wp = float3(dot(r0, p), dot(r1, p), dot(r2, p));\n"
    "    vNormal = float3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal));\n"
    "    gl_Position = mul(float4(wp, 1.0), uVP);\n"
    "    vWorld = float4(wp, min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z));\n"
    "    vTex = aTexCoord;\n"
    "    vRef = aPosition;\n"
    "}\n";
const char* kFsFlashChar =
    "float4 main(float2 vTex : TEXCOORD0, float4 vWorld : TEXCOORD1, float3 vNormal : TEXCOORD2, float3 vRef : TEXCOORD3,\n"
    "            uniform sampler2D uTex, uniform sampler2D uPal, uniform sampler2D uCookie, uniform float4 uTint,\n"
    "            uniform float4 uCut[6], uniform float4x4 uFlashVP, uniform float4 uFlashPos, uniform float4 uAtten) : COLOR\n"
    "{\n"
    "    float3 a = float3(dot(uCut[0].xyz, vRef) + uCut[0].w, dot(uCut[1].xyz, vRef) + uCut[1].w, dot(uCut[2].xyz, vRef) + uCut[2].w);\n"
    "    float3 b = float3(dot(uCut[3].xyz, vRef) + uCut[3].w, dot(uCut[4].xyz, vRef) + uCut[4].w, dot(uCut[5].xyz, vRef) + uCut[5].w);\n"
    "    clip(min(dot(a, a), dot(b, b)) - 1.0);\n"
    "    float4 bt = tex2D(uTex, vTex);\n"
    "    float u = bt.a * uTint.z + uTint.w;\n"
    "    float3 ts = tex2D(uPal, float2(u, uTint.x)).rgb;\n    float3 tc = tex2D(uPal, float2(u, uTint.y)).rgb;\n"
    "    float3 tinted = lerp(tc, ts, bt.g);\n"
    "    float3 albedo = uTint.z != 0.0 ? tinted : bt.rgb;\n"
    "    float4 lp = mul(float4(vWorld.xyz, 1.0), uFlashVP);\n"
    "    float3 c = tex2D(uCookie, float2(0.5, -0.5) * (lp.xy / max(lp.w, 0.001)) + 0.5).rgb * step(0.0, lp.w);\n"
    "    float3 l = uFlashPos.xyz - vWorld.xyz;\n"
    "    float d = length(l);\n"
    "    l = l / d;\n"
    "    float nl = saturate(dot(normalize(vNormal), l));\n"
    "    float at = saturate(uAtten.x + uAtten.y / d + uAtten.z / (d * d)) * saturate((uFlashPos.w - d) / (0.4 * uFlashPos.w));\n"
    "    return float4(albedo * c * (nl * at * uAtten.w * (1.0 - vWorld.w * vWorld.w)), 1.0);\n"
    "}\n";

// v0.64.1 the flashlight in the character's own pass, as the world's since 0.64.0: the same
// terms as kFsFlashChar (and as the world's same-pass programs), added to the cube's light before
// the albedo multiplies it: albedo x (light + flash) + fog = the own draw plus the added pass's
// albedo x flash, in one draw. The vertex side (vs_source) gives the cookie's projected
// coordinates (vProj: x, y, w through uFlashTex, the light's clip space with the cookie's scale
// and offset), the way to the light (vLight) and the normal; vColor.a is the fog amount.
#define CR_FL_IN "float3 vProj : TEXCOORD2, float3 vLight : TEXCOORD3, float3 vNormal : TEXCOORD4"
#define CR_FL_UNI "uniform sampler2D uCookie, uniform float4 uAtten, uniform float uFlashFar, uniform float uFade"
// v1.0.6 only where some of it arrives (world_renderer.cpp WR_FL_WHERE); the picture is grey, its red is all of it.
#define CR_FL_WHERE                                                                                                     \
    "    float ck = tex2Dproj(uCookie, vProj).r;\n    float dd = dot(vLight, vLight);\n    float3 light = vColor.rgb;\n"   \
    "    if (ck > 0.0 && vProj.z > 0.0 && dd * uFlashFar * uFlashFar < 6.25) {\n        float rd = rsqrt(dd);\n"         \
    "        float nl = saturate(dot(vNormal, vLight) * rsqrt(dot(vNormal, vNormal)) * rd);\n"                          \
    "        float at = saturate(uAtten.y * rd) * saturate(2.5 - dd * rd * uFlashFar);\n"
#define CR_FL_TERM CR_FL_WHERE "        light = light + ck * nl * at * uAtten.w * (1.0 - vColor.a);\n    }\n"
// v0.66.0 the light on a held or hanging survivor in that place (flashlight.h `cinematic`), added
// in linear light (world_renderer.cpp WR_FS_CINE_TERM: the same terms).
#define CR_CI_UNI CR_FL_UNI ", uniform float3 uFlashColor"
#define CR_CI_TERM                                                                                                      \
    CR_FL_WHERE                                                                                                         \
    "        ck = pow(max(ck * (1.0 - vColor.a), 0.0001), 2.2);\n"                                                      \
    "        light = pow(max(light, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) + uFlashColor * (nl * at * ck);\n" \
    "        light = pow(light, float3(0.4545455, 0.4545455, 0.4545455));\n    }\n"
#define CR_FS_FL(uni, term)                                                                                         \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, " CR_FL_IN ",\n"                                         \
    "            uniform sampler2D uTex, uniform float3 uFogColor, " uni ") : COLOR\n"                                    \
    "{\n    float4 t = tex2D(uTex, vTex);\n" term                                                                        \
    "    return float4(t.rgb * light * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n"
#define CR_FS_TINT_FL(uni, term)                                                                                    \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, " CR_FL_IN ",\n"                                         \
    "            uniform sampler2D uTex, uniform sampler2D uPal, uniform float4 uTint, uniform float3 uFogColor,\n"       \
    "            " uni ") : COLOR\n"                                                                                      \
    "{\n    float4 b = tex2D(uTex, vTex);\n    float u = b.a * uTint.z + uTint.w;\n"                                     \
    "    float3 s = tex2D(uPal, float2(u, uTint.x)).rgb;\n    float3 c = tex2D(uPal, float2(u, uTint.y)).rgb;\n" term     \
    "    return float4(lerp(c, s, b.g) * light * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n"
const char* kFsFl = CR_FS_FL(CR_FL_UNI, CR_FL_TERM);
const char* kFsCi = CR_FS_FL(CR_CI_UNI, CR_CI_TERM);
const char* kFsTintFl = CR_FS_TINT_FL(CR_FL_UNI, CR_FL_TERM);
const char* kFsTintCi = CR_FS_TINT_FL(CR_CI_UNI, CR_CI_TERM);
#define CR_CUT_FL_HEAD(extra, uni)                                                                                 \
    "float4 main(float4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vRef : TEXCOORD1, " CR_FL_IN ",\n"           \
    "            uniform sampler2D uTex,\n" extra "            uniform float4 uCut[6], uniform float3 uFogColor, " uni ") : COLOR\n" \
    "{\n"                                                                                                          \
    "    float3 a = float3(dot(uCut[0].xyz, vRef) + uCut[0].w, dot(uCut[1].xyz, vRef) + uCut[1].w, dot(uCut[2].xyz, vRef) + uCut[2].w);\n" \
    "    float3 b = float3(dot(uCut[3].xyz, vRef) + uCut[3].w, dot(uCut[4].xyz, vRef) + uCut[4].w, dot(uCut[5].xyz, vRef) + uCut[5].w);\n" \
    "    clip(min(dot(a, a), dot(b, b)) - 1.0);\n"
#define CR_FS_CUT_FL(uni, term)                                                                               \
    CR_CUT_FL_HEAD("", uni)                                                                                        \
    "    float4 t = tex2D(uTex, vTex);\n" term                                                                     \
    "    return float4(t.rgb * light * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n"
#define CR_FS_TINT_CUT_FL(uni, term)                                                                          \
    CR_CUT_FL_HEAD("            uniform sampler2D uPal, uniform float4 uTint,\n", uni)                             \
    "    float4 bt = tex2D(uTex, vTex);\n    float u = bt.a * uTint.z + uTint.w;\n"                                \
    "    float3 s = tex2D(uPal, float2(u, uTint.x)).rgb;\n    float3 c = tex2D(uPal, float2(u, uTint.y)).rgb;\n" term \
    "    return float4(lerp(c, s, bt.g) * light * (1.0 + vColor.a) + uFogColor * (vColor.a * vColor.a), uFade);\n}\n"
const char* kFsCutFl = CR_FS_CUT_FL(CR_FL_UNI, CR_FL_TERM);
const char* kFsCutCi = CR_FS_CUT_FL(CR_CI_UNI, CR_CI_TERM);
const char* kFsTintCutFl = CR_FS_TINT_CUT_FL(CR_FL_UNI, CR_FL_TERM);
const char* kFsTintCutCi = CR_FS_TINT_CUT_FL(CR_CI_UNI, CR_CI_TERM);
#undef CR_FS_TINT_CUT_FL
#undef CR_FS_CUT_FL
#undef CR_FS_TINT_FL
#undef CR_FS_FL
#undef CR_CI_TERM
#undef CR_CI_UNI
#undef CR_CUT_FL_HEAD
#undef CR_FL_TERM
#undef CR_FL_UNI
#undef CR_FL_IN

// The flashlight program, shared by every CharacterRenderer (compiled once: a link costs seconds).
struct FlashCharProgram {
    unsigned id = 0;
    int vp = -1, bones = -1, fog = -1, tex = -1, pal = -1, cookie = -1, tint = -1, cut = -1, flash_vp = -1, flash_pos = -1, atten = -1;
    bool tried = false;
};
FlashCharProgram g_fc;

}  // namespace

bool CharacterModel::load(const char* data_dir, const char* model_name, TexFilter filter, const char* dir, bool keep_mesh) {
    unload();
    snprintf(name, sizeof name, "%s", model_name);
    char path[192];
    snprintf(path, sizeof path, "%s/%s/%s.vchr", data_dir, dir, model_name);
    const uint64_t t0 = plat::now_us();
    int code = 0;
    const bool ahead = plat::file_ahead(path) == plat::Ahead::There;
    if (!plat::take_file(path, &file, &code)) {  // v1.1.0 or read ahead
        LOGI("character %s: read failed 0x%08X%s", model_name, static_cast<unsigned>(code), code == -1 ? " (out of memory)" : "");
        return false;
    }
    const char* err = nullptr;
    if (!vchrfmt::parse_vchr(file.data, file.size, &view, &err)) {
        LOGI("character %s: invalid: %s", model_name, err);
        file.release();
        return false;
    }
    const vchrfmt::VchrHeader& h = *view.header;
    if (h.bones.count > kMaxSkinBones) {
        LOGI("character %s: %u bones, the skinning program takes %u", model_name, h.bones.count, kMaxSkinBones);
        file.release();
        return false;
    }
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, h.vertices.count * sizeof(vchrfmt::VchrVertex), view.vertices, GL_STATIC_DRAW);
    glGenBuffers(1, &ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, h.indices.count * sizeof(uint16_t), view.indices, GL_STATIC_DRAW);
    const uint32_t nt = h.materials.count * h.variant_count;
    tex = static_cast<unsigned*>(calloc(nt ? nt : 1, sizeof(unsigned)));
    owned = static_cast<uint8_t*>(calloc(nt ? nt : 1, 1));
    pal = static_cast<unsigned*>(calloc(h.materials.count ? h.materials.count : 1, sizeof(unsigned)));
    tint = static_cast<float*>(calloc(nt ? nt * 4 : 4, sizeof(float)));
    for (uint32_t m = 0; m < h.materials.count; ++m) {
        const vchrfmt::VchrMaterial& mat = view.materials[m];
        if (!(mat.flags & vchrfmt::VCHRM_TINTED) || (mat.flags & vchrfmt::VCHRM_NODRAW)) continue;
        uint32_t pw = 0, ph = 0;
        pal[m] = acquire_vtex(data_dir, view.str(mat.reserved), filter, nullptr, nullptr, &pw, &ph);
        for (uint32_t v = 0; v < h.variant_count; ++v) {
            int skin = 0, cloth = 0;
            tintfmt::variant_rows(static_cast<int>(v), static_cast<int>(ph / 2), static_cast<int>(ph / 2), &skin, &cloth);
            tintfmt::shader_tint(skin, cloth, static_cast<int>(pw), static_cast<int>(ph), tint + (m * h.variant_count + v) * 4);
        }
    }
    for (uint32_t m = 0; m < h.materials.count; ++m) {
        const vchrfmt::VchrMaterial& mat = view.materials[m];
        if (mat.flags & vchrfmt::VCHRM_NODRAW) continue;  // no texture to load
        for (uint32_t v = 0; v < h.variant_count; ++v) {
            char tn[192];
            if (mat.flags & vchrfmt::VCHRM_VARIANTS) snprintf(tn, sizeof tn, "%s_v%u", view.str(mat.texture), v);
            else snprintf(tn, sizeof tn, "%s", view.str(mat.texture));
            // Non-variant materials share one texture across variants.
            if (!(mat.flags & vchrfmt::VCHRM_VARIANTS) && v > 0) {
                tex[m * h.variant_count + v] = tex[m * h.variant_count];
                continue;
            }
            // v0.43.3: the tint variants are extra copies of the same texture. When GPU memory
            // runs low (big maps such as No Mercy), a variant shares variant 0 instead of
            // failing, and a failed load also falls back to one that loaded, so an infected is
            // never drawn with the plain white texture while any of its textures exist. [Ours]
            // the reserve kept free for the rest of the map (particles, props, other models).
            // v0.63.4 phycont (textures may now go there, texture_cache.cpp) is left out on purpose:
            // it is the overflow for what loads after the infected (pickups, the survivors), not for
            // extra tints.
            constexpr size_t kReserve = 6u * 1024u * 1024u;
            if (v > 0 && tex[m * h.variant_count] &&
                vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) < kReserve + 512u * 1024u) {
                tex[m * h.variant_count + v] = tex[m * h.variant_count];
                ++tex_shared;
                continue;
            }
            uint32_t bytes = 0;
            bool was_shared = false;
            unsigned t = acquire_vtex(data_dir, tn, filter, &bytes, &was_shared);
            if (t) {
                owned[m * h.variant_count + v] = 1;
                if (was_shared) {
                    ++tex_shared;
                } else {
                    ++tex_loaded;
                    tex_bytes += bytes;
                }
            } else {
                ++tex_failed;
                for (uint32_t k = 0; k < v && !t; ++k) t = tex[m * h.variant_count + k];
            }
            tex[m * h.variant_count + v] = t;
        }
    }
    ok = true;
    LOGI("character %s: %u bones, %u verts, %u tris, %u meshes, %u materials x %u variants, %u textures (%u failed, %u shared, "
         "%u KB new), free VRAM %u KB, RAM %u KB, phycont %u KB, %.1f ms%s",
         model_name, h.bones.count, h.vertices.count, h.indices.count / 3, h.meshes.count, h.materials.count, h.variant_count,
         tex_loaded, tex_failed, tex_shared, tex_bytes / 1024, static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) / 1024),
         static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) / 1024), static_cast<unsigned>(vglMemFree(VGL_MEM_PHYCONT) / 1024),
         (plat::now_us() - t0) / 1000.0, ahead ? " (read ahead)" : "");
    if (!keep_mesh) drop_mesh();
    return true;
}

void CharacterModel::drop_mesh() {
    if (!ok || !view.vertices || file.lent) return;
    uint32_t at = 0;
    const uint32_t len = vchrfmt::vchr_mesh_hole(view, &at);
    if (!len) return;
    const size_t left = file.size - len;
    uint8_t* to = static_cast<uint8_t*>(memalign(16, left + 1));
    if (!to) return;
    vchrfmt::vchr_without_mesh(&view, at, len, to);
    to[left] = 0;
    file.release();
    file.data = to;
    file.size = left;
}

bool CharacterModel::make_face(const uint8_t* flexed) {
    if (!ok || face.ok()) return face.ok();
    if (!view.vertices) return false;
    const vchrfmt::VchrHeader& h = *view.header;
    face.to.assign(h.vertices.count, -1);
    face.first.assign(h.meshes.count, -1);
    std::vector<uint16_t> idx;
    for (uint32_t m = 0; m < h.meshes.count; ++m) {
        const vchrfmt::VchrMesh& me = view.meshes[m];
        bool moves = false;
        for (uint32_t k = 0; k < me.index_count && !moves; ++k) moves = flexed[view.indices[me.index_start + k]] != 0;
        if (!moves) continue;
        face.first[m] = static_cast<int32_t>(idx.size());
        for (uint32_t k = 0; k < me.index_count; ++k) {
            const uint16_t v = view.indices[me.index_start + k];
            if (face.to[v] < 0) {
                if (face.from.size() >= 32767) {
                    face = FaceMesh();
                    return false;
                }
                face.to[v] = static_cast<int16_t>(face.from.size());
                face.from.push_back(v);
            }
            idx.push_back(static_cast<uint16_t>(face.to[v]));
        }
    }
    if (idx.empty()) {
        face = FaceMesh();
        return false;
    }
    face.bind.resize(face.from.size());
    for (size_t k = 0; k < face.from.size(); ++k) face.bind[k] = view.vertices[face.from[k]];
    face.cur = face.bind;
    glGenBuffers(1, &face.vbo);
    glGenBuffers(1, &face.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, face.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizei>(idx.size() * sizeof(uint16_t)), idx.data(), GL_STATIC_DRAW);
    return true;
}

bool CharacterModel::make_shell(float cell) {
    if (!ok || shell_ibo) return shell_ibo != 0;
    if (!view.vertices) return false;
    const std::vector<uint16_t> idx = vchrfmt::vchr_shell(view, cell);
    if (idx.empty()) return false;
    glGenBuffers(1, &shell_ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, shell_ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizei>(idx.size() * sizeof(uint16_t)), idx.data(), GL_STATIC_DRAW);
    shell_count = static_cast<uint32_t>(idx.size());
    return true;
}

void CharacterModel::reset_face() {
    if (!face.bind.empty()) memcpy(face.cur.data(), face.bind.data(), face.bind.size() * sizeof face.bind[0]);
}

void CharacterModel::upload_face() {
    if (!face.ok() || !face.moved) return;
    glBindBuffer(GL_ARRAY_BUFFER, face.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizei>(face.cur.size() * sizeof(vchrfmt::VchrVertex)), face.cur.data(), GL_DYNAMIC_DRAW);
}

void CharacterModel::unload() {
    if (tex && view.header) {
        const uint32_t nt = view.header->materials.count * view.header->variant_count;
        // v0.49: one release per reference taken (copies made for shared variants took none).
        for (uint32_t i = 0; i < nt; ++i)
            if (tex[i] && owned && owned[i]) release_vtex(tex[i]);
    }
    free(tex);
    tex = nullptr;
    free(owned);
    owned = nullptr;
    if (pal && view.header)
        for (uint32_t m = 0; m < view.header->materials.count; ++m)
            if (pal[m]) release_vtex(pal[m]);
    free(pal);
    pal = nullptr;
    free(tint);
    tint = nullptr;
    if (vbo) glDeleteBuffers(1, &vbo);
    if (ibo) glDeleteBuffers(1, &ibo);
    if (shell_ibo) glDeleteBuffers(1, &shell_ibo);
    vbo = ibo = shell_ibo = 0;
    shell_count = 0;
    if (face.vbo) glDeleteBuffers(1, &face.vbo);
    if (face.ibo) glDeleteBuffers(1, &face.ibo);
    face = FaceMesh();
    file.release();
    view = vchrfmt::VchrView();
    tex_bytes = tex_loaded = tex_failed = tex_shared = 0;
    ok = false;
}

namespace {
// v0.54.7: the libraries loaded now (their objects live in fixed arrays, never move).
constexpr int kMaxLoadedLibs = 256;
AnimLibrary* g_loaded_libs[kMaxLoadedLibs];
int g_loaded_lib_count = 0;

// v0.55: the on-demand reads (any thread; one at a time) and their cost this window.
constexpr uint32_t kSplitFrom = 128u * 1024u;  // [Ours] smaller libraries load whole
plat::Mutex g_fetch_mu;  // v1.0.1 (a std::mutex is empty here)
struct FetchStats {
    uint32_t reads = 0, bytes = 0, failed = 0;
    double ms = 0, slowest_ms = 0;
    char slowest[64] = {};
};
FetchStats g_fetch;

bool pread_all(SceUID fd, void* dst, uint32_t bytes, uint64_t at) {
    uint8_t* p = static_cast<uint8_t*>(dst);
    while (bytes) {
        const int r = sceIoPread(fd, p, bytes, static_cast<SceOff>(at));
        if (r <= 0) return false;
        p += r;
        at += static_cast<uint32_t>(r);
        bytes -= static_cast<uint32_t>(r);
    }
    return true;
}

// v1.0.1 the reader: a thread that sleeps until there is something to read ahead.
anim::ReadAhead g_ahead;
SceUID g_ahead_wake = -1;
int ahead_entry(SceSize, void*) {
    for (;;)
        if (!g_ahead.step()) sceKernelWaitSema(g_ahead_wake, 1, nullptr);
    return 0;
}
bool ahead_ready() {
    static bool tried = false;
    if (tried) return g_ahead_wake >= 0;
    tried = true;
    const SceUID wake = sceKernelCreateSema("anim_read", 0, 0, 0x7FFFFFFF, nullptr);
    if (wake < 0) return false;
    // Below the sound's and the posing threads: it mostly waits for the card.
    const SceUID t = sceKernelCreateThread("anim_read", ahead_entry, 0x10000100 + 10, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, nullptr);
    if (t < 0) {
        sceKernelDeleteSema(wake);
        LOGI("animations: no thread to read them ahead (0x%08X)", static_cast<unsigned>(t));
        return false;
    }
    g_ahead_wake = wake;
    sceKernelStartThread(t, 0, nullptr);
    return true;
}
}  // namespace

void AnimLibrary::want(const char* const* activities, int count, size_t spare) {
    if (!ok || !anim_data || !ahead_ready()) return;
    std::vector<uint8_t> marked;
    anim::reach(view, activities, count, &marked);
    ask(marked, spare);
}

void AnimLibrary::want_labels(const char* const* labels, int count, size_t spare) {
    if (!ok || !anim_data || !ahead_ready()) return;
    std::vector<uint8_t> marked;
    anim::reach_labels(view, labels, count, &marked);
    ask(marked, spare);
}

void AnimLibrary::want_all() {
    if (!ok || !anim_data || !ahead_ready()) return;
    std::vector<uint8_t> marked(view.header->anims.count, 1);
    ask(marked, 16u << 20);
}

// Under g_fetch_mu, after an animation came in: a library that has them all needs its file no more (each one kept open takes
// one of the few a program may have).
void AnimLibrary::close_when_whole() {
    if (left == 0 || --left != 0 || fd < 0) return;
    sceIoClose(fd);
    fd = -1;
}

void AnimLibrary::ask(std::vector<uint8_t>& marked, size_t spare) {
    // [Ours] not when the heap runs short: what is needed then is read when it is, as before.
    size_t bytes = 0;
    for (uint32_t k = 0; k < marked.size(); ++k)
        if (marked[k] && !anim_data[k]) bytes += anim::data_bytes(view.anims[k]);
    if (!bytes) return;
    if (plat::heap_room() < spare + bytes) {
        LOGI("animation library %s: %u KB not read ahead, the heap has %u KB left", name, static_cast<unsigned>(bytes / 1024),
             static_cast<unsigned>(plat::heap_room() / 1024));
        return;
    }
    anim::ReadAhead::Source s;
    s.who = this;
    s.lib = &view;
    s.read = [](void* who, void* to, uint32_t n, uint32_t at) {
        const AnimLibrary* l = static_cast<const AnimLibrary*>(who);
        return pread_all(l->fd, to, n, uint64_t(l->blob_at) + at);
    };
    s.take = [](void* who, uint32_t k, uint8_t* data) { return static_cast<AnimLibrary*>(who)->take(k, data); };
    if (g_ahead.want(s, marked)) sceKernelSignalSema(g_ahead_wake, 1);
}

bool AnimLibrary::take(uint32_t k, uint8_t* data) {
    // The checks a whole file gets at load: the stride from the channel flags.
    const vchrfmt::VanmAnim& a = view.anims[k];
    uint32_t cb = 0, stride = 0;
    vchrfmt::vanm_anim_sizes(data, view.bone_count(), &cb, &stride);
    if (stride != a.frame_stride || uint64_t(a.constants) + cb > a.frame_data) return false;
    std::lock_guard<plat::Mutex> lock(g_fetch_mu);
    if (__atomic_load_n(&anim_data[k], __ATOMIC_ACQUIRE)) return false;  // somebody needed it meanwhile
    __atomic_store_n(&anim_data[k], data, __ATOMIC_RELEASE);
    read_bytes += anim::data_bytes(a);
    close_when_whole();
    return true;
}

bool animations_read(int ms) {
    for (int k = 0; k < ms && !g_ahead.idle(); ++k) plat::nap(1000);
    return g_ahead.idle();
}

bool AnimLibrary::load_split(const char* path) {
    const SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (f < 0) return false;
    const SceOff end = sceIoLseek(f, 0, SCE_SEEK_END);
    vchrfmt::VanmHeader h;
    if (end < static_cast<SceOff>(kSplitFrom) || end > 0x7FFFFFFF || !pread_all(f, &h, sizeof h, 0) ||
        memcmp(h.magic, vchrfmt::kVanmMagic, 4) != 0 || h.version != vchrfmt::kVanmVersion || h.file_size != static_cast<uint32_t>(end) ||
        h.blob.offset < sizeof h || h.blob.offset > h.file_size) {
        sceIoClose(f);
        return false;  // small, or not as expected: the whole-file path loads it (and says why not)
    }
    // Everything before the blob (header, bones, animations, sequences ...) says where the
    // animation data lies.
    uint8_t* head = static_cast<uint8_t*>(malloc(h.blob.offset));
    vchrfmt::VanmSplit sp;
    if (!head || !pread_all(f, head, h.blob.offset, 0) || !vchrfmt::vanm_split(head, h.blob.offset, &sp)) {
        free(head);
        sceIoClose(f);
        return false;
    }
    // The file without it: [0, hole_at) then [hole_at + hole_len, end).
    const uint32_t kept = h.file_size - sp.hole_len;
    uint8_t* buf = static_cast<uint8_t*>(memalign(16, kept + 1));
    bool ok = buf != nullptr;
    if (ok) {
        memcpy(buf, head, h.blob.offset);
        ok = pread_all(f, buf + h.blob.offset, sp.hole_at - h.blob.offset, h.blob.offset) &&
             pread_all(f, buf + sp.hole_at, kept - sp.hole_at, uint64_t(sp.hole_at) + sp.hole_len);
    }
    free(head);
    const char* err = nullptr;
    if (ok && !vchrfmt::parse_vanm(buf, kept, &view, &err, &sp)) {
        LOGI("animation library %s: not split (%s); loading it whole", name, err);
        ok = false;
    }
    if (ok) {
        anim_data = static_cast<const uint8_t**>(calloc(view.header->anims.count, sizeof *anim_data));
        failed = static_cast<uint8_t*>(calloc(view.header->anims.count, 1));
        ok = anim_data && failed;
    }
    if (!ok) {
        free(buf);
        free(anim_data);
        free(failed);
        anim_data = nullptr;
        failed = nullptr;
        view = vchrfmt::VanmView();
        sceIoClose(f);
        return false;
    }
    buf[kept] = 0;
    file.data = buf;
    file.size = kept;
    fd = f;
    left = view.header->anims.count;
    blob_at = h.blob.offset;
    view.anim_data = anim_data;
    view.fetch = &AnimLibrary::fetch_thunk;
    view.fetch_ctx = this;
    return true;
}

// Any thread (the posing workers too): reads animation `k`'s data, checks it, publishes it.
const uint8_t* AnimLibrary::fetch(uint32_t k) {
    std::lock_guard<plat::Mutex> lock(g_fetch_mu);
    if (const uint8_t* p = __atomic_load_n(&anim_data[k], __ATOMIC_ACQUIRE)) return p;  // another thread read it
    if (failed[k]) return nullptr;
    const uint64_t t0 = plat::now_us();
    const vchrfmt::VanmAnim& a = view.anims[k];
    const uint32_t n = a.frame_data + a.frames * a.frame_stride - a.channel_flags;
    uint8_t* p = static_cast<uint8_t*>(malloc(n));
    bool ok = p && fd >= 0 && pread_all(fd, p, n, uint64_t(blob_at) + a.channel_flags);
    if (ok) {
        // The checks a whole file gets at load: the stride from the channel flags.
        uint32_t cb = 0, stride = 0;
        vchrfmt::vanm_anim_sizes(p, view.bone_count(), &cb, &stride);
        ok = stride == a.frame_stride && uint64_t(a.constants) + cb <= a.frame_data;
    }
    const double ms = (plat::now_us() - t0) / 1000.0;
    if (!ok) {
        free(p);
        failed[k] = 1;
        ++g_fetch.failed;
        LOGI("animation library %s: animation %u (%s) could not be read; it plays the bind pose", name, k, view.str(a.name));
        return nullptr;
    }
    __atomic_store_n(&anim_data[k], p, __ATOMIC_RELEASE);
    read_bytes += n;
    close_when_whole();
    ++g_fetch.reads;
    g_fetch.bytes += n;
    g_fetch.ms += ms;
    if (ms > g_fetch.slowest_ms) {
        g_fetch.slowest_ms = ms;
        snprintf(g_fetch.slowest, sizeof g_fetch.slowest, "%s", view.str(a.name));
    }
    return p;
}

bool AnimLibrary::load(const char* data_dir, const char* lib_name, const char* dir) {
    if (!load_file(data_dir, lib_name, dir)) return false;
    const uint32_t n = view.header->sequences.count;
    view.act_keys = static_cast<uint32_t*>(malloc((n ? n : 1) * sizeof(uint32_t)));  // v0.65.0
    for (uint32_t s = 0; view.act_keys && s < n; ++s) view.act_keys[s] = vchrfmt::name_key(view.str(view.sequences[s].activity));
    return true;
}

bool AnimLibrary::load_file(const char* data_dir, const char* lib_name, const char* dir) {
    unload();
    snprintf(name, sizeof name, "%s", lib_name);
    char path[192];
    snprintf(path, sizeof path, "%s/%s/%s.vanm", data_dir, dir, lib_name);
    const uint64_t t0 = plat::now_us();
    // v1.1.0 one read ahead is there whole: nothing of it has to be read later.
    if (plat::file_ahead(path) != plat::Ahead::There && load_split(path)) {  // v0.55
        ok = true;
        view.used = static_cast<uint8_t*>(calloc(view.header->anims.count ? view.header->anims.count : 1, 1));
        if (g_loaded_lib_count < kMaxLoadedLibs) g_loaded_libs[g_loaded_lib_count++] = this;
        LOGI("animation library %s: %u bones, %u animations, %u sequences, %u KB (%u KB kept; animations read when first used), %.1f ms",
             lib_name, view.header->bones.count, view.header->anims.count, view.header->sequences.count,
             static_cast<unsigned>(view.header->file_size / 1024), static_cast<unsigned>(file.size / 1024), (plat::now_us() - t0) / 1000.0);
        return true;
    }
    int code = 0;
    if (!plat::take_file(path, &file, &code)) {
        LOGI("animation library %s: read failed 0x%08X%s", lib_name, static_cast<unsigned>(code), code == -1 ? " (out of memory)" : "");
        return false;
    }
    const char* err = nullptr;
    if (!vchrfmt::parse_vanm(file.data, file.size, &view, &err)) {
        LOGI("animation library %s: invalid: %s", lib_name, err);
        file.release();
        return false;
    }
    ok = true;
    view.used = static_cast<uint8_t*>(calloc(view.header->anims.count ? view.header->anims.count : 1, 1));  // v0.54.7
    if (g_loaded_lib_count < kMaxLoadedLibs) g_loaded_libs[g_loaded_lib_count++] = this;
    LOGI("animation library %s: %u bones, %u animations, %u sequences, %u KB, %.1f ms", lib_name, view.header->bones.count,
         view.header->anims.count, view.header->sequences.count, static_cast<unsigned>(file.size / 1024),
         (plat::now_us() - t0) / 1000.0);
    return true;
}

void AnimLibrary::unload() {
    if (anim_data) g_ahead.forget(this);  // v1.0.1 first: the reader has its file and its tables in hand
    for (int i = 0; i < g_loaded_lib_count; ++i)
        if (g_loaded_libs[i] == this) {
            g_loaded_libs[i] = g_loaded_libs[--g_loaded_lib_count];
            break;
        }
    free(view.used);
    view.used = nullptr;
    free(view.act_keys);
    view.act_keys = nullptr;
    if (anim_data) {  // v0.55
        for (uint32_t k = 0; view.header && k < view.header->anims.count; ++k) free(const_cast<uint8_t*>(anim_data[k]));
        free(anim_data);
        anim_data = nullptr;
    }
    free(failed);
    failed = nullptr;
    if (fd >= 0) sceIoClose(fd);
    fd = -1;
    blob_at = read_bytes = left = 0;
    file.release();
    view = vchrfmt::VanmView();
    ok = false;
}

void anim_usage_report(bool per_library) {
    uint64_t file_b = 0, anim_b = 0, used_b = 0, kept_b = 0;
    uint32_t anims = 0, used = 0, split = 0;
    for (int i = 0; i < g_loaded_lib_count; ++i) {
        const AnimLibrary& l = *g_loaded_libs[i];
        const vchrfmt::VanmView& v = l.view;
        if (!v.header || !v.used) continue;
        uint64_t lb = 0, lu = 0;
        uint32_t ln = 0;
        for (uint32_t k = 0; k < v.header->anims.count; ++k) {
            const vchrfmt::VanmAnim& a = v.anims[k];
            // [vchr_format.h] an animation's data: channel flags, constants, then the frames.
            const uint64_t b = static_cast<uint64_t>(a.frame_data) + static_cast<uint64_t>(a.frames) * a.frame_stride - a.channel_flags;
            lb += b;
            if (v.used[k]) {
                lu += b;
                ++ln;
            }
        }
        file_b += v.header->file_size;
        kept_b += l.file.size + l.read_bytes;
        if (l.anim_data) ++split;
        anim_b += lb;
        used_b += lu;
        anims += v.header->anims.count;
        used += ln;
        if (per_library)
            LOGI("animations used in %s: %u of %u (%u of %u KB of animation data; file %u KB, in memory %u KB)", l.name, ln,
                 v.header->anims.count, static_cast<unsigned>(lu / 1024), static_cast<unsigned>(lb / 1024),
                 static_cast<unsigned>(v.header->file_size / 1024), static_cast<unsigned>((l.file.size + l.read_bytes) / 1024));
    }
    LOGI("animations used: %u of %u in %d libraries (%u split), %u of %u KB of animation data; in memory %u KB of %u KB of files",
         used, anims, g_loaded_lib_count, split, static_cast<unsigned>(used_b / 1024), static_cast<unsigned>(anim_b / 1024),
         static_cast<unsigned>(kept_b / 1024), static_cast<unsigned>(file_b / 1024));
    FetchStats w;
    {
        std::lock_guard<plat::Mutex> lock(g_fetch_mu);
        w = g_fetch;
        g_fetch = FetchStats();
    }
    if (w.reads || w.failed)
        LOGI("animations read when first used: %u (%u KB) in %.1f ms, slowest %.2f ms (%s), %u failed", w.reads, w.bytes / 1024, w.ms,
             w.slowest_ms, w.slowest, w.failed);
    const anim::ReadAhead::Stats ra = g_ahead.take_stats();  // v1.0.1
    if (ra.reads || ra.failed)
        LOGI("animations read ahead: %u (%u KB) with %u reads, %u failed", ra.animations, ra.bytes / 1024, ra.reads, ra.failed);
}

int AnimLibrary::find_sequence(const char* label) const {
    if (!ok) return -1;
    for (uint32_t i = 0; i < view.header->sequences.count; ++i)
        if (strcmp(view.str(view.sequences[i].label), label) == 0) return static_cast<int>(i);
    return -1;
}

namespace {

// v0.64.1 the skinning vertex program: with the wound cut's bind-pose position (vRef,
// TEXCOORD1) and/or the same-pass flashlight's outputs (TEXCOORD2-4).
std::string vs_source(bool cut, bool flash) {
    std::string v = std::string(kVsHead) + kVsTail;
    const std::string o = "float2 out vTex : TEXCOORD0)";
    const size_t at = v.find(o);
    if (at == std::string::npos) return std::string();
    std::string outs = "float2 out vTex : TEXCOORD0";
    if (cut) outs += ",\n    float3 out vRef : TEXCOORD1";
    if (flash) outs += ",\n    float3 out vProj : TEXCOORD2,\n    float3 out vLight : TEXCOORD3,\n    float3 out vNormal : TEXCOORD4";
    v.replace(at, o.size(), outs + ")");
    std::string tail;
    if (cut) tail += "    vRef = aPosition;\n";
    if (flash) {
        const std::string u = "    uniform float4 uFog[3],\n";
        const size_t ua = v.find(u);
        if (ua == std::string::npos) return std::string();
        v.insert(ua + u.size(), "    uniform float4x4 uFlashTex,\n    uniform float3 uFlashPos,\n");
        tail += "    vProj = mul(float4(wp, 1.0), uFlashTex).xyw;\n    vLight = uFlashPos - wp;\n    vNormal = n;\n";
    }
    v.insert(v.rfind("}"), tail);
    return v;
}

using Prog = CharacterRenderer::Program;

bool link_program(Prog& p, GLuint vs, const char* fs_src, const char* what, bool cut) {
    GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, fs_src, what);
    if (!vs || !fs) return false;
    p.id = glCreateProgram();
    glAttachShader(p.id, vs);
    glAttachShader(p.id, fs);
    glBindAttribLocation(p.id, 0, "aPosition");
    glBindAttribLocation(p.id, 1, "aNormal");
    glBindAttribLocation(p.id, 2, "aTexCoord");
    glBindAttribLocation(p.id, 3, "aBones");
    glBindAttribLocation(p.id, 4, "aWeights");
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("%s program link failed", what);
        glDeleteProgram(p.id);
        p.id = 0;
        return false;
    }
    p.vp = glGetUniformLocation(p.id, "uVP");
    p.bones = glGetUniformLocation(p.id, "uBones");
    p.cube = glGetUniformLocation(p.id, "uCube");
    p.fog = glGetUniformLocation(p.id, "uFog");
    p.fog_color = glGetUniformLocation(p.id, "uFogColor");
    p.tex = glGetUniformLocation(p.id, "uTex");
    p.pal = glGetUniformLocation(p.id, "uPal");
    p.tint = glGetUniformLocation(p.id, "uTint");
    p.cut = glGetUniformLocation(p.id, "uCut");
    p.flash_tex = glGetUniformLocation(p.id, "uFlashTex");
    p.flash_pos = glGetUniformLocation(p.id, "uFlashPos");
    p.atten = glGetUniformLocation(p.id, "uAtten");
    p.flash_far = glGetUniformLocation(p.id, "uFlashFar");
    p.flash_rgb = glGetUniformLocation(p.id, "uFlashColor");
    p.cookie = glGetUniformLocation(p.id, "uCookie");
    p.fade = glGetUniformLocation(p.id, "uFade");
    if (p.fade != -1) {  // v0.67.0 solid, but for the draws that say otherwise (draw)
        glUseProgram(p.id);
        glUniform1f(p.fade, 1.f);
    }
    return p.bones != -1 && (!cut || p.cut != -1);
}

// v0.64.1 linked by the first init(), copied by the rest.
struct SharedPrograms {
    bool tried = false;
    Prog prog, tint, cutp, cutt, outline, outline_many, fl[4], ci[4], see;
    bool merge = false, cine = false;
    unsigned white = 0;
};
SharedPrograms g_sh;

}  // namespace

bool CharacterRenderer::init() {
    if (g_sh.tried) {  // v0.64.1 linked once, shared
        if (!g_sh.prog.id) return false;
    } else {
        g_sh.tried = true;
        const uint64_t t0 = plat::now_us();
        // One vertex program for each set of outputs, shared by the programs that use it.
        const std::string src_plain = vs_source(false, false), src_cut = vs_source(true, false);
        const GLuint vs_plain = compile_shader(GL_CG_VERTEX_SHADER_EXT, src_plain.c_str(), "character vertex");
        if (!link_program(g_sh.prog, vs_plain, kFs, "character fragment", false)) {
            g_sh.prog = Prog();
            return false;
        }
        if (!g_fc.tried) {  // v0.51.2 the flashlight pass (optional: without it characters are not lit by it)
            g_fc.tried = true;
            GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, kVsFlashChar, "character flashlight vertex");
            GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsFlashChar, "character flashlight fragment");
            if (vs && fs) {
                g_fc.id = glCreateProgram();
                glAttachShader(g_fc.id, vs);
                glAttachShader(g_fc.id, fs);
                glBindAttribLocation(g_fc.id, 0, "aPosition");
                glBindAttribLocation(g_fc.id, 1, "aNormal");
                glBindAttribLocation(g_fc.id, 2, "aTexCoord");
                glBindAttribLocation(g_fc.id, 3, "aBones");
                glBindAttribLocation(g_fc.id, 4, "aWeights");
                glLinkProgram(g_fc.id);
                GLint ok = 0;
                glGetProgramiv(g_fc.id, GL_LINK_STATUS, &ok);
                if (!ok) {
                    glDeleteProgram(g_fc.id);
                    g_fc.id = 0;
                } else {
                    g_fc.vp = glGetUniformLocation(g_fc.id, "uVP");
                    g_fc.bones = glGetUniformLocation(g_fc.id, "uBones");
                    g_fc.fog = glGetUniformLocation(g_fc.id, "uFog");
                    g_fc.tex = glGetUniformLocation(g_fc.id, "uTex");
                    g_fc.pal = glGetUniformLocation(g_fc.id, "uPal");
                    g_fc.cookie = glGetUniformLocation(g_fc.id, "uCookie");
                    g_fc.tint = glGetUniformLocation(g_fc.id, "uTint");
                    g_fc.cut = glGetUniformLocation(g_fc.id, "uCut");
                    g_fc.flash_vp = glGetUniformLocation(g_fc.id, "uFlashVP");
                    g_fc.flash_pos = glGetUniformLocation(g_fc.id, "uFlashPos");
                    g_fc.atten = glGetUniformLocation(g_fc.id, "uAtten");
                }
            }
            LOGI("character flashlight program: %s", g_fc.id ? "ready" : "unavailable");
        }
        // v0.49: optional; without it a tinted infected draws its grey tint base.
        if (!link_program(g_sh.tint, vs_plain, kFsTint, "character tint fragment", false) || g_sh.tint.pal == -1 ||
            g_sh.tint.tint == -1) {
            LOGI("character tint program unavailable");
            g_sh.tint = Prog();
        }
        // v0.66.0 the same two with an opacity (optional).
        if (!link_program(g_sh.see, vs_plain, kFsSee, "character see-through fragment", false) || g_sh.see.fade == -1) g_sh.see = Prog();
        // v0.50.2: the wound programs (optional: without them wounds do not cut).
        const GLuint vs_cut = compile_shader(GL_CG_VERTEX_SHADER_EXT, src_cut.c_str(), "character cut vertex");
        if (!link_program(g_sh.cutp, vs_cut, kFsCut, "character cut fragment", true)) {
            LOGI("character cut program unavailable: wounds are not cut");
            g_sh.cutp = Prog();
        } else if (g_sh.tint.id && (!link_program(g_sh.cutt, vs_cut, kFsTintCut, "character tint cut fragment", true) ||
                                    g_sh.cutt.pal == -1 || g_sh.cutt.tint == -1)) {
            LOGI("character tint cut program unavailable");
            g_sh.cutt = Prog();
        }
        // v0.64.1 the same-pass flashlight programs, one for each program above (optional:
        // without them the flashlight is the added pass).
        if (g_fc.id) {
            const std::string src_fl = vs_source(false, true), src_flcut = vs_source(true, true);
            const GLuint vs_fl = compile_shader(GL_CG_VERTEX_SHADER_EXT, src_fl.c_str(), "character same-pass flashlight vertex");
            const GLuint vs_flcut = g_sh.cutp.id ? compile_shader(GL_CG_VERTEX_SHADER_EXT, src_flcut.c_str(), "character same-pass flashlight cut vertex") : 0;
            const Prog* bases[4] = {&g_sh.prog, &g_sh.tint, &g_sh.cutp, &g_sh.cutt};
            const char* fss[2][4] = {{kFsFl, kFsTintFl, kFsCutFl, kFsTintCutFl}, {kFsCi, kFsTintCi, kFsCutCi, kFsTintCutCi}};
            const char* names[2][4] = {{"character same-pass flashlight fragment", "character same-pass flashlight tint fragment",
                                        "character same-pass flashlight cut fragment", "character same-pass flashlight tint cut fragment"},
                                       {"character red light fragment", "character red light tint fragment",
                                        "character red light cut fragment", "character red light tint cut fragment"}};
            for (int set = 0; set < 2; ++set) {  // v0.66.0 [1]: the light on a held survivor
                Prog* const out = set ? g_sh.ci : g_sh.fl;
                bool all = true;
                for (int i = 0; i < 4 && all; ++i) {
                    if (!bases[i]->id) continue;
                    Prog& f = out[i];
                    const bool cut = i >= 2, tinted = (i & 1) != 0;
                    if (!link_program(f, cut ? vs_flcut : vs_fl, fss[set][i], names[set][i], cut) || f.flash_tex == -1 ||
                        f.flash_pos == -1 || f.atten == -1 || f.flash_far == -1 || f.cookie == -1 || (set && f.flash_rgb == -1) ||
                        (tinted && (f.pal == -1 || f.tint == -1)))
                        all = false;
                }
                (set ? g_sh.cine : g_sh.merge) = all;
                if (!all)
                    for (int i = 0; i < 4; ++i) {
                        if (out[i].id) glDeleteProgram(out[i].id);
                        out[i] = Prog();
                    }
                LOGI("character %s programs: %s", set ? "red light" : "same-pass flashlight",
                     all ? "ready" : set ? "unavailable (that light leaves them out)" : "unavailable (the added pass is used)");
            }
        }
        // v0.50: the glow outline program (optional: without it nothing glows). v1.0.6 and the one for more bones.
        const GLuint fs = compile_shader(GL_CG_FRAGMENT_SHADER_EXT, kFsOutline, "outline fragment");
        const std::string many = outline_many_source();
        for (int k = 0; k < 2; ++k) {
            GLuint vs = compile_shader(GL_CG_VERTEX_SHADER_EXT, k ? many.c_str() : kVsOutline, k ? "outline vertex, more bones" : "outline vertex");
            Prog& o = k ? g_sh.outline_many : g_sh.outline;
            if (vs && fs) {
                o.id = glCreateProgram();
                glAttachShader(o.id, vs);
                glAttachShader(o.id, fs);
                glBindAttribLocation(o.id, 0, "aPosition");
                glBindAttribLocation(o.id, 1, "aNormal");
                glBindAttribLocation(o.id, 3, "aBones");
                glBindAttribLocation(o.id, 4, "aWeights");
                glLinkProgram(o.id);
                GLint ok = 0;
                glGetProgramiv(o.id, GL_LINK_STATUS, &ok);
                if (!ok) {
                    LOGI("outline program link failed");
                    glDeleteProgram(o.id);
                    o.id = 0;
                } else {
                    o.vp = glGetUniformLocation(o.id, "uVP");
                    o.bones = glGetUniformLocation(o.id, "uBones");
                    o.tint = glGetUniformLocation(o.id, "uColor");
                    o.pal = glGetUniformLocation(o.id, "uExpand");
                }
            }
        }
        const uint8_t px[4] = {255, 255, 255, 255};
        glGenTextures(1, &g_sh.white);
        glBindTexture(GL_TEXTURE_2D, g_sh.white);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        LOGI("character program ready in %.0f ms", (plat::now_us() - t0) / 1000.0);
    }
    prog_ = g_sh.prog;
    tint_ = g_sh.tint;
    cutp_ = g_sh.cutp;
    cutt_ = g_sh.cutt;
    outline_ = g_sh.outline;
    outline_many_ = g_sh.outline_many;
    for (int i = 0; i < 4; ++i) {
        fl_[i] = g_sh.fl[i];
        ci_[i] = g_sh.ci[i];
    }
    see_ = g_sh.see;
    merge_ = g_sh.merge;
    have_cine_ = g_sh.cine;
    white_ = g_sh.white;
    return true;
}

const Flashlight* g_flashlight = nullptr;
float g_scene = 1.f;

void CharacterRenderer::begin(const rmath::Mat4& vp, const float fog[3], const float fog_color[3]) {
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    // v0.51.2 the flashlight this frame; v0.64.1 in the characters' own pass unless the
    // comparison asks for the added pass.
    float fog_u[12];
    rmath::fog_uniforms(vp, fog, fog_u);  // v0.65.0 the game's fog (fog_math.h)
    flash_ = g_fc.id && g_flashlight && g_flashlight->lit() && (!g_flashlight->cinematic || have_cine_);
    flash_cine_ = flash_ && g_flashlight->cinematic;  // v0.66.0 in the characters' own pass only
    flash_merge_ = flash_cine_ || (flash_ && merge_ && !g_flashlight->two_pass);
    // The programs are shared: the renderers drawn after the first with the same view, fog and
    // light find these uniforms already set.
    static struct {
        float vp[16], fog[3], fog_color[3], light[16], pos[3], far_z, rgb[3];
        bool set;
    } fl_sets[2] = {};
    auto& fl_set = fl_sets[flash_cine_ ? 1 : 0];
    if (flash_merge_ && !(fl_set.set && !memcmp(fl_set.vp, vp.m, sizeof fl_set.vp) && !memcmp(fl_set.fog, fog, sizeof fl_set.fog) &&
                          !memcmp(fl_set.fog_color, fog_color, sizeof fl_set.fog_color) &&
                          !memcmp(fl_set.light, g_flashlight->vp.m, sizeof fl_set.light) && !memcmp(fl_set.pos, g_flashlight->pos, sizeof fl_set.pos) &&
                          fl_set.far_z == g_flashlight->far_z && !memcmp(fl_set.rgb, g_flashlight->rgb, sizeof fl_set.rgb))) {
        const Flashlight& fl = *g_flashlight;
        memcpy(fl_set.vp, vp.m, sizeof fl_set.vp);
        memcpy(fl_set.fog, fog, sizeof fl_set.fog);
        memcpy(fl_set.fog_color, fog_color, sizeof fl_set.fog_color);
        memcpy(fl_set.light, fl.vp.m, sizeof fl_set.light);
        memcpy(fl_set.pos, fl.pos, sizeof fl_set.pos);
        fl_set.far_z = fl.far_z;
        memcpy(fl_set.rgb, fl.rgb, sizeof fl_set.rgb);
        fl_set.set = true;
        // The cookie's [SDK] (0.5, -0.5) scale and 0.5 offset after the light's projection, as
        // the world's same-pass programs (column-major).
        const rmath::Mat4 bias = {{0.5f, 0.f, 0.f, 0.f, 0.f, -0.5f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.5f, 0.5f, 0.f, 1.f}};
        const rmath::Mat4 tex_vp = rmath::mul(bias, fl.vp);
        for (const Program& p : flash_cine_ ? ci_ : fl_) {
            if (!p.id) continue;
            glUseProgram(p.id);
            glUniformMatrix4fv(p.vp, 1, GL_FALSE, vp.m);
            glUniform4fv(p.fog, 3, fog_u);
            glUniform3f(p.fog_color, fog_color[0], fog_color[1], fog_color[2]);
            glUniform1i(p.tex, 0);
            if (p.pal != -1) glUniform1i(p.pal, 1);
            glUniformMatrix4fv(p.flash_tex, 1, GL_FALSE, tex_vp.m);
            glUniform3f(p.flash_pos, fl.pos[0], fl.pos[1], fl.pos[2]);
            glUniform4f(p.atten, Flashlight::kConstant, Flashlight::kLinear, Flashlight::kQuadratic, Flashlight::kScale);
            glUniform1f(p.flash_far, 1.f / (0.4f * fl.far_z));
            glUniform1i(p.cookie, 2);
            if (p.flash_rgb != -1) glUniform3f(p.flash_rgb, fl.rgb[0], fl.rgb[1], fl.rgb[2]);
        }
    }
    for (const Program* pp : {&see_, &cutt_, &cutp_, &tint_, &prog_}) {  // prog_ last: it stays bound
        const Program& p = *pp;
        if (!p.id) continue;
        glUseProgram(p.id);
        glUniformMatrix4fv(p.vp, 1, GL_FALSE, vp.m);
        glUniform4fv(p.fog, 3, fog_u);
        glUniform3f(p.fog_color, fog_color[0], fog_color[1], fog_color[2]);
        glUniform1i(p.tex, 0);
        if (p.pal != -1) glUniform1i(p.pal, 1);
    }
    cur_ = &prog_;
    cutting_ = false;
    vp_ = vp;
    memcpy(fog_, fog, sizeof fog_);
    ModelLight::fallback(cube_);
    scene_cube();
    if (flash_) {
        const Flashlight& fl = *g_flashlight;
        flash_frustum_ = rmath::frustum_from(fl.vp);
        const float pos4[4] = {fl.pos[0], fl.pos[1], fl.pos[2], fl.far_z};
        glUseProgram(g_fc.id);
        glUniformMatrix4fv(g_fc.vp, 1, GL_FALSE, vp.m);
        glUniform4fv(g_fc.fog, 3, fog_u);
        glUniform1i(g_fc.tex, 0);
        glUniform1i(g_fc.pal, 1);
        glUniform1i(g_fc.cookie, 2);
        glUniformMatrix4fv(g_fc.flash_vp, 1, GL_FALSE, fl.vp.m);
        glUniform4fv(g_fc.flash_pos, 1, pos4);
        glUniform4f(g_fc.atten, Flashlight::kConstant, Flashlight::kLinear, Flashlight::kQuadratic, Flashlight::kScale);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, fl.cookie);
        glUseProgram(prog_.id);
    }
    glActiveTexture(GL_TEXTURE0);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
}

// v0.51.2 the flashlight's pass over the model just drawn, when its box can be in the light.
void CharacterRenderer::bind_vertices(unsigned vbo, unsigned ibo) {
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    const GLsizei stride = sizeof(vchrfmt::VchrVertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, pos)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, normal)));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, uv)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, bone)));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, weight)));
}

void CharacterRenderer::draw_mesh(const CharacterModel& m, uint32_t mesh, bool* on_face) {
    const vchrfmt::VchrMesh& me = m.view.meshes[mesh];
    const bool face = m.face.moved && m.face.ok() && m.face.first[mesh] >= 0;
    if (face != *on_face) {
        if (face) bind_vertices(m.face.vbo, m.face.ibo);
        else bind_vertices(m.vbo, m.ibo);
        *on_face = face;
    }
    const uint32_t first = face ? static_cast<uint32_t>(m.face.first[mesh]) : me.index_start;
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(me.index_count), GL_UNSIGNED_SHORT,
                   reinterpret_cast<void*>(static_cast<uintptr_t>(first) * sizeof(uint16_t)));
}

// Whether the model can be in the flashlight's light. [Ours] the test: the bind-pose box carried
// by bone 0 and grown by half its diagonal (a posed limb can reach beyond the bind pose); only
// skips models certainly outside.
bool CharacterRenderer::in_flash(const CharacterModel& m, const float* skin) const {
    const vchrfmt::VchrHeader& h = *m.view.header;
    const float* b0 = skin;  // bone 0's 3x4 rows
    float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
    float diag = 0;
    for (int k = 0; k < 3; ++k) diag += (h.bounds_max[k] - h.bounds_min[k]) * (h.bounds_max[k] - h.bounds_min[k]);
    const float grow = 0.5f * sqrtf(diag);
    for (int c = 0; c < 8; ++c) {
        const float p[3] = {(c & 1) ? h.bounds_max[0] : h.bounds_min[0], (c & 2) ? h.bounds_max[1] : h.bounds_min[1],
                            (c & 4) ? h.bounds_max[2] : h.bounds_min[2]};
        for (int r = 0; r < 3; ++r) {
            const float w = b0[r * 4] * p[0] + b0[r * 4 + 1] * p[1] + b0[r * 4 + 2] * p[2] + b0[r * 4 + 3];
            if (w - grow < mn[r]) mn[r] = w - grow;
            if (w + grow > mx[r]) mx[r] = w + grow;
        }
    }
    return !rmath::aabb_outside(flash_frustum_, mn, mx);
}

// v0.51.2 the flashlight's added pass over the model just drawn (v0.64.1 only when the same-pass
// programs are off or the comparison asks for it; the caller tests in_flash).
void CharacterRenderer::flash_pass(const CharacterModel& m, const float* skin, uint32_t variant, uint32_t body,
                                   CharacterDrawStats* stats) {
    const vchrfmt::VchrHeader& h = *m.view.header;
    glUseProgram(g_fc.id);
    glUniform4fv(g_fc.bones, static_cast<GLsizei>(h.bones.count * 3), skin);
    static const float kNoCut[24] = {0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0};
    glUniform4fv(g_fc.cut, 6, cutting_ ? cuts_ : kNoCut);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);  // the frame's depth test is GL_LEQUAL (the world sets it): equal depth passes
    static const float kNoTint[4] = {0, 0, 0, 0};
    bind_vertices(m.vbo, m.ibo);
    bool on_face = false;
    for (uint32_t i = 0; i < h.meshes.count; ++i) {
        const vchrfmt::VchrMesh& me = m.view.meshes[i];
        if (me.material < h.materials.count && (m.view.materials[me.material].flags & vchrfmt::VCHRM_NODRAW)) continue;
        if (see_through(m, i)) continue;
        const int part = vchrfmt::mesh_body_part(me);
        if (part >= 0 && (part >= 8 || static_cast<int>((body >> (part * 4)) & 15u) != vchrfmt::mesh_submodel(me))) continue;
        const unsigned t = m.tex[me.material * h.variant_count + variant];
        const bool tinted = m.pal && me.material < h.materials.count && m.pal[me.material] && t;
        glUniform4fv(g_fc.tint, 1, tinted ? m.tint + (me.material * h.variant_count + variant) * 4 : kNoTint);
        if (tinted) {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m.pal[me.material]);
            glActiveTexture(GL_TEXTURE0);
        }
        glBindTexture(GL_TEXTURE_2D, t ? t : white_);
        draw_mesh(m, i, &on_face);
        if (stats) ++stats->draws;
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glUseProgram(cur_->id);
}

// v0.66.6 a part that is drawn blended, once everything solid is there.
bool CharacterRenderer::see_through(const CharacterModel& m, uint32_t mesh) const {
    const uint32_t k = m.view.meshes[mesh].material;
    return see_.id && k < m.view.header->materials.count && (m.view.materials[k].flags & (vchrfmt::VCHRM_TRANSLUCENT | vchrfmt::VCHRM_ADDS));
}

void CharacterRenderer::draw(const CharacterModel& m, const float* skin, uint32_t variant, CharacterDrawStats* stats, uint32_t body) {
    if (!m.ok || !cur_) return;
    const vchrfmt::VchrHeader& h = *m.view.header;
    if (variant >= h.variant_count) variant = 0;
    const bool fading = opacity_ < 1.f;  // v0.66.0
    if (opacity_ <= 0.f) return;
    if (fading) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
    }
    const bool lit = flash_ && (!fading || flash_merge_) && in_flash(m, skin);
    const bool merged = lit && flash_merge_;  // v0.64.1 lit in its own draws
    glUniform4fv(cur_->bones, static_cast<GLsizei>(h.bones.count * 3), skin);
    glUniform3fv(cur_->cube, 6, &cube_[0][0]);
    bind_vertices(m.vbo, m.ibo);
    bool on_face = false, late = false;
    const Program* faded[4];  // v0.67.0 those whose opacity is not 1 now
    int n_faded = 0;
    for (uint32_t i = 0; i < h.meshes.count; ++i) {
        const vchrfmt::VchrMesh& me = m.view.meshes[i];
        const uint32_t flags = me.material < h.materials.count ? m.view.materials[me.material].flags : 0u;
        if (flags & vchrfmt::VCHRM_NODRAW) continue;
        const int part = vchrfmt::mesh_body_part(me);
        if (part >= 0 && (part >= 8 || static_cast<int>((body >> (part * 4)) & 15u) != vchrfmt::mesh_submodel(me))) continue;
        if (see_through(m, i)) {
            late = true;
            continue;
        }
        const unsigned t = m.tex[me.material * h.variant_count + variant];
        // v0.49: a tinted material uses the tint program with its palette on unit 1.
        const bool tinted = tint_.id && m.pal && me.material < h.materials.count && m.pal[me.material] && t;
        const Program* want = tinted ? &tint_ : &prog_;
        if (cutting_) want = tinted ? (cutt_.id ? &cutt_ : &tint_) : &cutp_;
        if (merged) want = &(flash_cine_ ? ci_ : fl_)[want == &prog_ ? 0 : want == &tint_ ? 1 : want == &cutp_ ? 2 : 3];
        if (want != cur_) {
            glUseProgram(want->id);
            cur_ = want;
            glUniform4fv(cur_->bones, static_cast<GLsizei>(h.bones.count * 3), skin);
            glUniform3fv(cur_->cube, 6, &cube_[0][0]);
        }
        if (want->cut != -1) glUniform4fv(want->cut, 6, cuts_);
        if (fading && std::find(faded, faded + n_faded, want) == faded + n_faded && n_faded < 4) {
            glUniform1f(want->fade, opacity_);
            faded[n_faded++] = want;
        }
        if (tinted) {
            glUniform4fv(want->tint, 1, m.tint + (me.material * h.variant_count + variant) * 4);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m.pal[me.material]);
            glActiveTexture(GL_TEXTURE0);
        }
        glBindTexture(GL_TEXTURE_2D, t ? t : white_);
        if (flags & vchrfmt::VCHRM_NOCULL) glDisable(GL_CULL_FACE);
        draw_mesh(m, i, &on_face);
        if (flags & vchrfmt::VCHRM_NOCULL) glEnable(GL_CULL_FACE);
        if (stats) {
            ++stats->draws;
            stats->triangles += me.index_count / 3;
            stats->flash_merged += merged;
        }
    }
    if (late) {
        Late l;
        l.m = &m;
        l.skin = late_skin_.size();
        l.variant = variant;
        l.body = body;
        l.opacity = opacity_;
        memcpy(l.cube, cube_, sizeof l.cube);
        // How deep in the view the middle of its box is (carried by bone 0, as in in_flash).
        float c[3], at[3];
        for (int k = 0; k < 3; ++k) c[k] = 0.5f * (h.bounds_min[k] + h.bounds_max[k]);
        for (int k = 0; k < 3; ++k) at[k] = skin[k * 4] * c[0] + skin[k * 4 + 1] * c[1] + skin[k * 4 + 2] * c[2] + skin[k * 4 + 3];
        l.depth = vp_.m[3] * at[0] + vp_.m[7] * at[1] + vp_.m[11] * at[2] + vp_.m[15];
        late_skin_.insert(late_skin_.end(), skin, skin + h.bones.count * 12);
        late_.push_back(l);
    }
    if (lit && !merged) flash_pass(m, skin, variant, body, stats);
    if (fading) {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        for (int k = 0; k < n_faded; ++k) {
            glUseProgram(faded[k]->id);
            glUniform1f(faded[k]->fade, 1.f);
        }
        if (n_faded) glUseProgram(cur_->id);
    }
    if (stats) {
        ++stats->characters;
        stats->bones += h.bones.count;
    }
}

void CharacterRenderer::set_cuts(const float* rows, int n) {
    cutting_ = n > 0 && cutp_.id != 0;
    if (!cutting_) return;
    // An unused ellipsoid: every point maps to (2, 0, 0), outside.
    for (int e = 0; e < 2; ++e)
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 4; ++k)
                cuts_[e * 12 + r * 4 + k] = e < n ? rows[e * 12 + r * 4 + k] : (r == 0 && k == 3 ? 2.f : 0.f);
}

void CharacterRenderer::light_cube(const float p[3], bool boosted, const float* other, float out[6][3]) {
    if (g_model_light) g_model_light->cube_at(p, out, boosted, other);
    else ModelLight::fallback(out);
}

void CharacterRenderer::set_light(const float cube[6][3]) {
    memcpy(cube_, cube, sizeof cube_);
    scene_cube();
}

void CharacterRenderer::light_at(const float p[3], bool boosted, const float* other) {
    light_cube(p, boosted, other, cube_);
    scene_cube();
}

void CharacterRenderer::paint(uint32_t color) {
    if (!color) return;
    for (int k = 0; k < 3; ++k) {
        const float c = tone::shown(static_cast<float>((color >> (8 * k)) & 255u) * (1.f / 255.f));
        for (float(&side)[3] : cube_) side[k] *= c;
    }
}

void CharacterRenderer::scene_cube() {
    if (g_scene == 1.f) return;  // v0.66.0 the scene is dimmed: its light on the models with it
    for (float(&side)[3] : cube_)
        for (float& c : side) c *= g_scene;
}

void CharacterRenderer::outline_begin() {
    if (!cur_ || !outline_.id) return;
    cur_ = &outline_;
    outline_vp_[0] = outline_vp_[1] = false;
    glDisableVertexAttribArray(2);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
}

const CharacterRenderer::Program* CharacterRenderer::outline_for(const CharacterModel& m) {
    if (!m.ok || cur_ != &outline_) return nullptr;
    const uint32_t bones = m.view.header->bones.count;
    const bool many = bones > kOutlineBones;
    if (bones > kOutlineBonesMany || (many && !outline_many_.id)) return nullptr;  // [Ours] none of what glows has more
    const Program* p = many ? &outline_many_ : &outline_;
    glUseProgram(p->id);
    if (!outline_vp_[many]) glUniformMatrix4fv(p->vp, 1, GL_FALSE, vp_.m);
    outline_vp_[many] = true;
    return p;
}

void CharacterRenderer::outline_draw(const CharacterModel& m, const float* skin, bool coarse, CharacterDrawStats* stats) {
    const vchrfmt::VchrHeader& h = *m.view.header;
    const Program& p = h.bones.count > kOutlineBones ? outline_many_ : outline_;
    coarse = coarse && m.shell_ibo;
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, coarse ? m.shell_ibo : m.ibo);
    glUniform4fv(p.bones, static_cast<GLsizei>(h.bones.count * 3), skin);
    const GLsizei stride = sizeof(vchrfmt::VchrVertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, pos)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, normal)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, bone)));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(vchrfmt::VchrVertex, weight)));
    if (coarse) {
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(m.shell_count), GL_UNSIGNED_SHORT, nullptr);
        if (stats) ++stats->draws, stats->triangles += m.shell_count / 3;
        return;
    }
    for (uint32_t i = 0; i < h.meshes.count; ++i) {
        const vchrfmt::VchrMesh& me = m.view.meshes[i];
        if (me.material < h.materials.count && (m.view.materials[me.material].flags & vchrfmt::VCHRM_NODRAW)) continue;
        if (vchrfmt::mesh_body_part(me) >= 0 && vchrfmt::mesh_submodel(me) != 0) continue;
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(me.index_count), GL_UNSIGNED_SHORT,
                       reinterpret_cast<void*>(static_cast<uintptr_t>(me.index_start) * sizeof(uint16_t)));
        if (stats) ++stats->draws, stats->triangles += me.index_count / 3;
    }
}

// Marks the silhouette in stencil bit 2 ...
void CharacterRenderer::outline_mark(const CharacterModel& m, const float* skin, bool coarse, CharacterDrawStats* stats) {
    const Program* p = outline_for(m);
    if (!p) return;
    glStencilMask(0x02);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glStencilFunc(GL_ALWAYS, 0x02, 0x02);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glUniform4f(p->tint, 0.f, 0.f, 0.f, 0.f);
    glUniform2f(p->pal, 0.f, 0.f);
    outline_draw(m, skin, coarse, stats);
}

// ... and draws it pushed out 2 pixels where nothing is marked: a ring round it (as the map props' glow,
// WorldRenderer::draw_glows).
void CharacterRenderer::outline_ring(const CharacterModel& m, const float* skin, const float rgb[3], bool coarse, CharacterDrawStats* stats) {
    const Program* p = outline_for(m);
    if (!p) return;
    glStencilMask(0x02);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilFunc(GL_NOTEQUAL, 0x02, 0x02);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);  // once a pixel: the colour is added, and a body lies over itself many times
    glUniform4f(p->tint, rgb[0], rgb[1], rgb[2], 1.f);
    glUniform2f(p->pal, 2.f * 2.f / 960.f, 2.f * 2.f / 544.f);
    outline_draw(m, skin, coarse, stats);
}

void CharacterRenderer::outline(const CharacterModel& m, const float* skin, const float rgb[3], CharacterDrawStats* stats) {
    outline_mark(m, skin, false, stats);
    outline_ring(m, skin, rgb, false, stats);
}

void CharacterRenderer::outline_end() {
    if (cur_ != &outline_) return;
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilMask(0xFF);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glEnableVertexAttribArray(2);
    glUseProgram(prog_.id);
    cur_ = &prog_;
}

// v0.66.6 the see-through parts of what was drawn since begin(), from the farthest to the nearest: over what is
// behind them, and without hiding what comes after. [Ours] the flashlight does not light them.
void CharacterRenderer::draw_late() {
    if (late_.empty()) return;
    std::sort(late_.begin(), late_.end(), [](const Late& a, const Late& b) { return a.depth > b.depth; });
    const Program& p = see_;
    glUseProgram(p.id);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    for (const Late& l : late_) {
        const CharacterModel& m = *l.m;
        const vchrfmt::VchrHeader& h = *m.view.header;
        glUniform4fv(p.bones, static_cast<GLsizei>(h.bones.count * 3), late_skin_.data() + l.skin);
        glUniform3fv(p.cube, 6, &l.cube[0][0]);
        glUniform1f(p.fade, l.opacity);
        bind_vertices(m.vbo, m.ibo);
        bool on_face = false;
        for (uint32_t i = 0; i < h.meshes.count; ++i) {
            const vchrfmt::VchrMesh& me = m.view.meshes[i];
            if (!see_through(m, i)) continue;
            const uint32_t flags = m.view.materials[me.material].flags;
            const int part = vchrfmt::mesh_body_part(me);
            if (part >= 0 && (part >= 8 || static_cast<int>((l.body >> (part * 4)) & 15u) != vchrfmt::mesh_submodel(me))) continue;
            const unsigned t = m.tex[me.material * h.variant_count + l.variant];
            if ((flags & vchrfmt::VCHRM_NODRAW) || !t) continue;
            // [SDK] SetDefaultBlendingShadowState.
            const bool adds = flags & vchrfmt::VCHRM_ADDS, blends = flags & vchrfmt::VCHRM_TRANSLUCENT;
            glBlendFunc(blends ? GL_SRC_ALPHA : GL_ONE, adds ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            const bool both = !(flags & vchrfmt::VCHRM_SIDES) || (flags & vchrfmt::VCHRM_NOCULL);
            if (both) glDisable(GL_CULL_FACE);
            glBindTexture(GL_TEXTURE_2D, t);
            draw_mesh(m, i, &on_face);
            if (both) glEnable(GL_CULL_FACE);
        }
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    late_.clear();
    late_skin_.clear();
}

void CharacterRenderer::end() {
    draw_late();
    for (int i = 0; i < 5; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glDisable(GL_CULL_FACE);
    // Leave no buffer or program bound: the overlay draws fixed-function from client memory,
    // and with a buffer still bound its pointers read as offsets into it (nothing drawn).
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    cur_ = nullptr;
}

}  // namespace render
