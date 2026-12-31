// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "particle_renderer.h"

#include "../platform/jobs.h"
#include "shader_cache.h"

#include "flashlight.h"
#include "fog_math.h"
#include "pixel_vis.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include <algorithm>

#include "texture_cache.h"
#include "../platform/log.h"
#include "../platform/timer.h"

namespace render {

namespace {

// What a corner holds, in numbers: its place; where in the picture, once, or for this frame and the next, or for
// two frames of each of two sequences; its colour; how far the next frame has come in (for both sequences).
constexpr int kOneFloats = 3 + 2 + 4, kTwoFloats = 3 + 4 + 4 + 1, kDualFloats = 3 + 8 + 4 + 2;
constexpr size_t kMaxQuads = 16384;  // 65,536 corners: the 16-bit index limit
// A picture as wide as this on the screen is drawn as the shape round what shows of it (sprite_shape.h): eight
// corners to work out instead of four, some thousand pixels fewer to draw. [Ours]
constexpr float kTrimPixels = 56.f;
constexpr size_t kTrimMost = kMaxQuads / 2;

// CG, created as GL_CG_*_SHADER_EXT (see character_renderer.cpp). Effects lie ten and more deep over each other,
// so every instruction counts: about 0.15 ms a full-screen layer at 222 MHz (docs/AUDIT_perf_baseline.md). What
// a program can be given by its corners is worked out there: v1.0.6 the colour holds the light already, and each
// frame's share of the blend: 2 instructions a pixel where it was 3, 3 for two frames where it was 5, 5 to 7 with
// $additive or $addself where it was 7 to 9. The colour goes at half precision (0.55.7), as a texture coordinate:
// it can be greater than 1.
//
// v1.0.6 No fog: [Bin] none of spritecard_ps20b's programs has any. What the game's vertex program
// takes from the alpha of the few materials with $vertexfogamount is in the corner's alpha already (draw).
//
// v0.66.2 [Bin] spritecard_ps20b (static 0, 384), spritecard_vs20 and stdshader_dx9.dll (0x10034fe0): in linear
// light, texture x vertex colour x $overbrightfactor; $addself: x alpha x (1 + $addself) too, drawn premultiplied
// (ONE, ONE_MINUS_SRC_ALPHA). A product stays one in display space with the factor to the 1/2.2 (light_of).
// The blending is the game's in linear light too, ours on the display's values: what is faint and bright (the
// edge of a flame) comes out too dark. [Ours] uParams.y and z lift its alpha: a (y - z a), fitted to the exact
// result over dark pictures (light_of).
//
// 0.55.5 A material without $blendframes reads its frame once: its blend is always 0 (particles::frame_uv).
const char* kVsOne =
    "void main(float3 aPosition, float2 aTexCoord, float4 aColor, uniform float4x4 uVP,\n"
    "    float4 out gl_Position : POSITION, float2 out vTex : TEXCOORD0, half4 out vColor : TEXCOORD1)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vTex = aTexCoord;\n"
    "    vColor = half4(aColor);\n"
    "}\n";
const char* kVsTwo =
    "void main(float3 aPosition, float4 aTexCoord, float4 aColor, float aBlend, uniform float4x4 uVP,\n"
    "    float4 out gl_Position : POSITION, float2 out vTex : TEXCOORD0, float2 out vTex2 : TEXCOORD1,\n"
    "    half4 out vColor : TEXCOORD2, half4 out vColor2 : TEXCOORD3)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vTex = aTexCoord.xy;\n"
    "    vTex2 = aTexCoord.zw;\n"
    "    vColor = half4(aColor * (1.0 - aBlend));\n"
    "    vColor2 = half4(aColor * aBlend);\n"
    "}\n";
// v1.0.6 [Bin] spritecard_ps20b static 195 ($dualsequence with $sequence_blend_mode 1): the colour is the
// second sequence's, the alpha the first's; each blends its own two frames.
const char* kVsDual =
    "void main(float3 aPosition, float4 aTexCoord, float4 aTexCoord2, float4 aColor, float2 aBlend, uniform float4x4 uVP,\n"
    "    float4 out gl_Position : POSITION, float2 out vTex : TEXCOORD0, float2 out vTex2 : TEXCOORD1,\n"
    "    float2 out vTex3 : TEXCOORD2, float2 out vTex4 : TEXCOORD3, half4 out vColor : TEXCOORD4, half4 out vColor2 : TEXCOORD5)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vTex = aTexCoord.xy;\n"
    "    vTex2 = aTexCoord.zw;\n"
    "    vTex3 = aTexCoord2.xy;\n"
    "    vTex4 = aTexCoord2.zw;\n"
    "    vColor = half4(aColor * float4(1.0 - aBlend.yyy, 1.0 - aBlend.x));\n"
    "    vColor2 = half4(aColor * aBlend.yyyx);\n"
    "}\n";
#define PR_ONE                                                                                            \
    "half4 main(float2 vTex : TEXCOORD0, half4 vColor : TEXCOORD1, uniform sampler2D uTex, uniform float4 uParams) : COLOR\n" \
    "{\n"                                                                                               \
    "    half4 c = half4(tex2D(uTex, vTex)) * vColor;\n"
#define PR_TWO                                                                                            \
    "half4 main(float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, half4 vColor : TEXCOORD2, half4 vColor2 : TEXCOORD3,\n" \
    "    uniform sampler2D uTex, uniform float4 uParams) : COLOR\n"                                    \
    "{\n"                                                                                               \
    "    half4 c = half4(tex2D(uTex, vTex)) * vColor + half4(tex2D(uTex, vTex2)) * vColor2;\n"
#define PR_DUAL                                                                                           \
    "half4 main(float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, float2 vTex3 : TEXCOORD2, float2 vTex4 : TEXCOORD3,\n" \
    "    half4 vColor : TEXCOORD4, half4 vColor2 : TEXCOORD5, uniform sampler2D uTex, uniform float4 uParams) : COLOR\n" \
    "{\n"                                                                                               \
    "    half3 t = half3(tex2D(uTex, vTex3).rgb) * vColor.rgb + half3(tex2D(uTex, vTex4).rgb) * vColor2.rgb;\n" \
    "    half a = half(tex2D(uTex, vTex).a) * vColor.a + half(tex2D(uTex, vTex2).a) * vColor2.a;\n"  \
    "    half4 c = half4(t, a);\n"
#define PR_ALPHA "    return c;\n}\n"
#define PR_ADD "    return c * (half4(1.0h, 1.0h, 1.0h, half(uParams.y)) - half4(0.0h, 0.0h, 0.0h, half(uParams.z)) * c.a);\n}\n"
#define PR_ADDSELF "    half k = c.a * (half(uParams.y) - half(uParams.z) * c.a);\n    return half4(c.rgb * k, c.a);\n}\n"
const char* kFs[3][3] = {
    {PR_ONE PR_ALPHA, PR_ONE PR_ADD, PR_ONE PR_ADDSELF},     // one frame
    {PR_TWO PR_ALPHA, PR_TWO PR_ADD, PR_TWO PR_ADDSELF},     // $blendframes
    {PR_DUAL PR_ALPHA, PR_DUAL PR_ADD, PR_DUAL PR_ADDSELF},  // $dualsequence
};
#undef PR_ONE
#undef PR_TWO
#undef PR_DUAL
#undef PR_ALPHA
#undef PR_ADD
#undef PR_ADDSELF

// v1.0.6 The Smoker's tongue (Cable) alone has the world's fog: [Bin] cable_ps20b.
const char* kVsCable =
    "void main(float3 aPosition, float2 aTexCoord, float4 aColor, uniform float4x4 uVP, uniform float4 uFog[3],\n"
    "    float4 out gl_Position : POSITION, float2 out vTex : TEXCOORD0, half4 out vColor : TEXCOORD1, half2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = half2(0.0, min(saturate((length(float2(dot(gl_Position, uFog[1]), dot(gl_Position, uFog[2]))) - uFog[0].x) * uFog[0].y), uFog[0].z));\n"
    "    vTex = aTexCoord;\n"
    "    vColor = half4(aColor);\n"
    "}\n";
const char* kFsCable =
    "half4 main(float2 vTex : TEXCOORD0, half4 vColor : TEXCOORD1, half2 vMisc : TEXCOORD2,\n"
    "    uniform sampler2D uTex, uniform float3 uFogColor) : COLOR\n"
    "{\n"
    "    half4 c = half4(tex2D(uTex, vTex)) * vColor;\n"
    "    return half4(lerp(c.rgb, half3(uFogColor), vMisc.y * vMisc.y), c.a);\n}\n";

// v0.66.2 [Bin] spritecard_ps20b with $distancealpha: the texture where its alpha is a half or more,
// nothing elsewhere; the outline between its four edges, rising and falling smoothly; worked out in
// linear light. The outline's colour comes in the next frame's place (these don't blend frames).
// uParams: $overbrightfactor (as shown), $outlinealpha, $outline. uEdge: $outlinestart0,
// 1 / (start1 - start0), 1 / (end1 - end0), $outlineend1.
const char* kVsCut =
    "void main(float3 aPosition, float4 aTexCoord, float4 aColor, float aBlend, uniform float4x4 uVP,\n"
    "    float4 out gl_Position : POSITION, half4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float2 out vTex2 : TEXCOORD1, half2 out vMisc : TEXCOORD2)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vMisc = half2(aBlend, 0.0);\n"
    "    vColor = half4(aColor);\n"
    "    vTex = aTexCoord.xy;\n"
    "    vTex2 = aTexCoord.zw;\n"
    "}\n";
const char* kFsCut =
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, float2 vTex2 : TEXCOORD1, half2 vMisc : TEXCOORD2,\n"
    "    uniform sampler2D uTex, uniform float4 uParams, uniform float4 uEdge) : COLOR\n"
    "{\n"
    "    float4 t = tex2D(uTex, vTex);\n"
    "    float inside = step(0.5, t.a);\n"
    "    float3 c = pow(max(t.rgb * vColor.rgb, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) * inside;\n"
    "    float a = t.a * inside;\n"
    "    float u = saturate((t.a - uEdge.x) * uEdge.y);\n"
    "    float v = saturate((uEdge.w - t.a) * uEdge.z);\n"
    "    float f = min(u * u * (3.0 - 2.0 * u), v * v * (3.0 - 2.0 * v)) * uParams.z;\n"
    "    float3 o = pow(max(float3(vTex2.x, vTex2.y, vMisc.x), float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2));\n"
    "    c = c + (o - c) * f;\n"
    "    a = a + (uParams.y - a) * f;\n"
    "    float3 rgb = pow(max(c, float3(0.000001, 0.000001, 0.000001)), float3(0.4545455, 0.4545455, 0.4545455)) * uParams.x;\n"
    "    return half4(half3(rgb), half(a * vColor.a));\n}\n";

// v0.66.2 [Bin] spritecard_ps20b static 1152 ($mod2x: DST_COLOR, SRC_COLOR): twice what is behind it times this,
// in linear light: one half leaves it as it is. Display values: the root of twice that, halved. v1.0.6 the
// colour's part by the corners (uParams.x: twice $overbrightfactor); a texture without colour (a fire's
// glow on the ground) needs only one of its three.
const char* kVsMod2x =
    "void main(float3 aPosition, float2 aTexCoord, float4 aColor, uniform float4x4 uVP, uniform float4 uParams,\n"
    "    float4 out gl_Position : POSITION, float2 out vTex : TEXCOORD0, half4 out vColor : TEXCOORD1)\n"
    "{\n"
    "    gl_Position = mul(float4(aPosition, 1.0), uVP);\n"
    "    vTex = aTexCoord;\n"
    "    vColor = half4(half3(pow(max(aColor.rgb, float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) * uParams.x), half(aColor.a));\n"
    "}\n";
#define PR_MOD(LIGHT)                                                                                     \
    "half4 main(float2 vTex : TEXCOORD0, half4 vColor : TEXCOORD1, uniform sampler2D uTex) : COLOR\n" \
    "{\n"                                                                                               \
    "    half4 t = half4(tex2D(uTex, vTex));\n"                                                        \
    "    half a = t.a * vColor.a;\n" LIGHT                                                              \
    "    rgb = pow(max(rgb, float3(0.0001, 0.0001, 0.0001)), float3(0.4545455, 0.4545455, 0.4545455)) * 0.5;\n" \
    "    return half4(half3(rgb), a);\n"                                                               \
    "}\n"
const char* kFsMod2x[2] = {
    PR_MOD("    float3 rgb = 1.0 - a + pow(max(float3(t.rgb), float3(0.0001, 0.0001, 0.0001)), float3(2.2, 2.2, 2.2)) * a * vColor.rgb;\n"),
    PR_MOD("    float g = pow(max(float(t.g), 0.0001), 2.2);\n    float3 rgb = 1.0 - a + g * a * vColor.rgb;\n"),
};
#undef PR_MOD

// The light of a sprite's colour, and uParams.y and z of its program: see above.
void light_of(const vpcf::Material& m, float out[3]) {
    const float k = m.overbright * (m.blend == vpcf::BLEND_ADDSELF ? 1.f + m.addself : 1.f), l2 = log2f(fmaxf(k, 1.f));
    float lift = 1.f;
    if (m.blend == vpcf::BLEND_ADDSELF) lift = 1.13f + 0.2f * l2;
    else if (m.blend == vpcf::BLEND_ADDITIVE) lift = fmaxf(1.f, 0.55f + 0.35f * l2);
    out[0] = powf(fmaxf(k, 0.f), 1.f / 2.2f);
    out[1] = lift;
    out[2] = lift - 1.f;
}

// v0.66.2 the goo: [Bin] refract_ps20b, the combination with $spitternoisetexture. The picture
// behind, pushed by the normal map x its alpha x $refractamount x the particle's alpha; times the
// particle's colour in linear light; its green lifted, the more the darker it is, by a noise laid
// over the world (200 units a tile). No fog ($nofog). uParams: twice the push across and up, and less
// that push; uTop: the share of the picture's texture that is the screen. v1.0.6 premultiplied; for a
// colour without blue (all the game has) a shorter one: 36 instructions a pixel where it was 46.
const char* kVsGoo =
    "void main(float3 aPosition, float2 aTexCoord, float4 aColor, uniform float4x4 uVP, uniform float uTop,\n"
    "    float4 out gl_Position : POSITION, half4 out vColor : COLOR, float2 out vTex : TEXCOORD0,\n"
    "    float3 out vAt : TEXCOORD1, float2 out vNoise : TEXCOORD2, half4 out vTone : TEXCOORD3)\n"
    "{\n"
    "    float4 p = mul(float4(aPosition, 1.0), uVP);\n"
    "    gl_Position = p;\n"
    "    vAt = float3((p.x + p.w) * 0.5, (p.y + p.w) * 0.5 * uTop, p.w);\n"
    "    vNoise = aPosition.xy * 0.005;\n"
    "    vColor = half4(half3(pow(max(aColor.rgb, float3(0.000001, 0.000001, 0.000001)), float3(0.4545455, 0.4545455, 0.4545455))), half(aColor.a));\n"
    "    vTone = half4(half3(aColor.rgb * 0.3333333), 0.0h);\n"
    "    vTex = aTexCoord + 0.5;\n"
    "}\n";
#define PR_GOO                                                                                            \
    "half4 main(half4 vColor : COLOR, float2 vTex : TEXCOORD0, float3 vAt : TEXCOORD1, float2 vNoise : TEXCOORD2, half4 vTone : TEXCOORD3,\n" \
    "    uniform sampler2D uTex, uniform sampler2D uScene, uniform sampler2D uNoise, uniform float4 uParams) : COLOR\n" \
    "{\n"                                                                                               \
    "    float4 n = tex2D(uTex, vTex);\n"                                                              \
    "    float al = n.a * vColor.a;\n"                                                                 \
    "    float2 at = vAt.xy / vAt.z + (n.xy * uParams.xy + uParams.zw) * al;\n"                        \
    "    float k = tex2D(uNoise, vNoise).r * 3.0;\n"
const char* kFsGoo[2] = {
    PR_GOO
    "    float2 s = tex2D(uScene, at).rg + 0.0001;\n"
    "    float2 c = pow(s, float2(2.2, 2.2)) * vTone.xy;\n"
    "    float avg = c.x + c.y;\n"
    "    float g = c.y * max(3.0, k * (12.0 - 9.0 * saturate(avg * 50.0))) + k * (0.0125 - 0.0125 * saturate(avg * 5.0)) + 0.000001;\n"
    "    return half4(half4(half(s.x) * vColor.r, half(pow(g, 0.4545455)), 0.0h, 1.0h) * half(al));\n"
    "}\n",
    PR_GOO
    "    float3 s = tex2D(uScene, at).rgb + 0.0001;\n"
    "    float3 c = pow(s, float3(2.2, 2.2, 2.2)) * vTone.rgb;\n"
    "    float avg = c.r + c.g + c.b;\n"
    "    float g = c.g * max(3.0, k * (12.0 - 9.0 * saturate(avg * 50.0))) + k * (0.0125 - 0.0125 * saturate(avg * 5.0)) + 0.000001;\n"
    "    return half4(half4(half(s.x) * vColor.r, half(pow(g, 0.4545455)), half(s.z) * vColor.b, 1.0h) * half(al));\n"
    "}\n",
};
#undef PR_GOO
// A colour as it is, uParams, where draw_goo marks and unmarks: the goo's own corners under it, so that it
// covers the very same pixels at the very same depths.
const char* kFsPlain = "half4 main(uniform float4 uParams) : COLOR\n{\n    return half4(uParams);\n}\n";

// A corner of the goo: its place, where in the picture (half of -1..1), the colour and alpha.
struct GooVertex {
    float pos[3];
    int16_t at[2];
    uint16_t color[4];
};
static_assert(sizeof(GooVertex) == 24, "layout");
constexpr int kRing = sprite::kRays * 6, kFan = sprite::kRays * 3, kBlobCorners = sprite::kRays * 2 + 1;
constexpr uint32_t kGooBit = 0x80;          // of the stencil: no other use has it (outlines: 0x01, 0x02)
constexpr float kGooSmallest = 24.f * 24.f;  // pixels: a smaller sprite is drawn plainly
constexpr float kScreenPixels = 960.f * 544.f;

inline float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// How a flat picture lies before the eye: about how many pixels it covers, and how many units of it the
// farthest of them is wide, seen as slantwise as it is (what the graphics chip chooses the mip by). `rel`: from
// the eye to its middle; `f`: pixels for a unit one unit away.
void seen(const float x[3], const float y[3], const float rel[3], float f, float* area, float* unit) {
    const float n[3] = {x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
    const float off = fabsf(dot3(n, rel)), l = sqrtf(dot3(rel, rel)), far = l + sqrtf(dot3(x, x) + dot3(y, y));
    *area = l > 1e-3f ? 4.f * off * f * f / (l * l * l) : 0.f;
    *unit = off > 1e-6f ? far * far * sqrtf(dot3(n, n)) / (f * off) : 1e6f;
}

// Which mips a picture with this many texels a pixel reads: 0 to kCloseMip, 1 to kFarMip, 2 others. (The
// textures' filter takes the nearest one, so there is half a level to spare.)
inline int level_of(float texels) { return texels <= 1 << sprite::kCloseMip ? 0 : texels <= 1 << sprite::kFarMip ? 1 : 2; }

}  // namespace

bool ParticleRenderer::init() {
    const uint64_t t0 = plat::now_us();
    // 0.55.5: one vertex program for all that take the same corners; vitaGL counts a shader's programs.
    auto vertex = [](const char* source, const char* what) { return compile_shader(GL_CG_VERTEX_SHADER_EXT, source, what); };
    static const char* sets[3] = {"one-frame", "blended-frame", "two-sequence"};
    static const char* names[3] = {"alpha", "additive", "addself"};
    const GLuint vs[3] = {vertex(kVsOne, "particle one-frame vertex"), vertex(kVsTwo, "particle blended-frame vertex"), vertex(kVsDual, "particle two-sequence vertex")};
    char what[64];
    for (int s = 0; s < 3; ++s)
        for (int b = 0; b < 3; ++b) {
            snprintf(what, sizeof what, "particle %s %s", sets[s], names[b]);
            if (!build(progs_[s][b], vs[s], kFs[s][b], what)) return false;
        }
    // v0.66.2 If one of these fails its sprites are drawn as the others are, the goo not at all.
    build(cut_, vertex(kVsCut, "cut vertex"), kFsCut, "cut sprite");
    build(cable_, vertex(kVsCable, "cable vertex"), kFsCable, "cable");
    const GLuint vm = vertex(kVsMod2x, "brightening vertex"), vg = vertex(kVsGoo, "goo vertex");
    build(mod_[0], vm, kFsMod2x[0], "brightening sprite");
    build(mod_[1], vm, kFsMod2x[1], "brightening sprite, grey");
    build(goo_[0], vg, kFsGoo[0], "goo");
    build(goo_[1], vg, kFsGoo[1], "goo with blue");
    build(goo_plain_, vg, kFsPlain, "goo's mark");
    ready_ = true;
    LOGI("particle programs ready in %.0f ms", (plat::now_us() - t0) / 1000.0);
    return true;
}

bool ParticleRenderer::build(Prog& p, unsigned vs, const char* source, const char* what) {
    const GLuint fs = vs ? compile_shader(GL_CG_FRAGMENT_SHADER_EXT, source, what) : 0;
    if (!fs) return false;
    p.id = glCreateProgram();
    glAttachShader(p.id, vs);
    glAttachShader(p.id, fs);
    static const char* names[5] = {"aPosition", "aTexCoord", "aTexCoord2", "aColor", "aBlend"};
    for (GLuint i = 0; i < 5; ++i) glBindAttribLocation(p.id, i, names[i]);
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGI("particle %s program link failed", what);
        glDeleteProgram(p.id);
        p.id = 0;
        return false;
    }
    p.vp = glGetUniformLocation(p.id, "uVP");
    p.fog = glGetUniformLocation(p.id, "uFog");
    p.fog_color = glGetUniformLocation(p.id, "uFogColor");
    p.tex = glGetUniformLocation(p.id, "uTex");
    p.params = glGetUniformLocation(p.id, "uParams");
    p.edge = glGetUniformLocation(p.id, "uEdge");
    p.scene = glGetUniformLocation(p.id, "uScene");
    p.noise = glGetUniformLocation(p.id, "uNoise");
    p.top = glGetUniformLocation(p.id, "uTop");
    return true;
}

void ParticleRenderer::load(const char* data_dir, const vpcf::View& v) {
    tex_.assign(v.header ? v.header->materials.count : 0, 0u);
    for (size_t i = 0; i < tex_.size(); ++i) {
        const char* name = v.str(v.materials[i].texture);
        // Materials sharing a texture share one copy.
        size_t same = i;
        for (size_t j = 0; j < i; ++j)
            if (v.materials[j].texture == v.materials[i].texture) {
                same = j;
                break;
            }
        if (same != i) {
            tex_[i] = tex_[same];
            continue;
        }
        // Sheet frames reach the texture's edges: no wrapping into the opposite side (a
        // clamped texture is its own entry in the shared registry).
        // v1.0.1 A rope's goes on along it.
        const bool ends = !(v.looks && v.looks[i].look == vpcf::LOOK_CABLE);
        tex_[i] = acquire_vtex(data_dir, name, TexFilter::Bilinear, nullptr, nullptr, nullptr, nullptr, nullptr, ends);
        LOGI("particles: material %s -> %s %s", v.str(v.materials[i].name), name, tex_[i] ? "loaded" : "MISSING");
    }
    // v1.0.6 $blendframes is on unless a material says otherwise, but most show pictures that stand still.
    moves_.assign(tex_.size(), 0);
    for (size_t i = 0; i < moves_.size(); ++i)
        for (uint32_t s = 0; s < v.materials[i].seq_count; ++s)
            if (v.materials[i].blendframes && v.sequences[v.materials[i].seq_first + s].frame_count > 1) moves_[i] = 1;
    noise_.assign(tex_.size(), 0u);  // v0.66.2
    for (size_t i = 0; v.looks && i < noise_.size(); ++i)
        if (v.looks[i].look == vpcf::LOOK_REFRACT) {
            noise_[i] = acquire_vtex(data_dir, v.str(v.looks[i].noise), TexFilter::Bilinear);
            LOGI("particles: material %s bends the picture behind it, noise %s %s", v.str(v.materials[i].name), v.str(v.looks[i].noise),
                 noise_[i] ? "loaded" : "MISSING");
        }
    glBindTexture(GL_TEXTURE_2D, 0);
}

bool ParticleRenderer::bends_light(const particles::System& s, bool seen) const {
    const vpcf::View& v = s.view();
    if (!ready_ || !goo_[0].id || !v.looks) return false;
    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (d.material == vpcf::kNone || v.looks[d.material].look != vpcf::LOOK_REFRACT) continue;
        if (!seen || (in.visible && !in.dormant && !in.p.empty())) return true;
    }
    return false;
}

// v1.1.0 Drawn in two steps. The corners of every renderer of every system are worked out first, each into its own stretch
// of verts_ (and, for those with eight corners, idx_): that is most of the work, and the job workers share it (set_jobs). Then the
// main thread issues the draws in the systems' order, as before: the same corners, the same draws. The goo is one after another.
namespace {
int rope_cuts(const vpcf::Op& r) { return static_cast<int>(fminf(8.f, fmaxf(1.f, r.p[0]))); }
constexpr size_t kArena = 64 * 1024;  // floats: what waits to be drawn is at most this (or one large system)
}  // namespace

void ParticleRenderer::draw(const particles::System& s, const ParticleView& pv, bool view_model, ParticleDrawStats* stats) {
    if (!ready_) return;
    const vpcf::View& v = s.view();
    bool any = false;
    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (!in.p.empty() && d.material != vpcf::kNone && in.view_model == view_model &&
            d.material < tex_.size() && tex_[d.material])
            any = true;
    }
    if (!any) return;

    ++view_;  // each program gets the view when it is first used in it
    // Pixels for a unit one unit away: half the picture's height, as the projection widens it.
    const float* to = pv.view_proj.m;
    focal_ = whole_ ? 0.f : 0.5f * pv.pixels * sqrtf(to[1] * to[1] + to[5] * to[5] + to[9] * to[9]);
    const float focal = focal_;
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    for (int i = 0; i < 5; ++i) glEnableVertexAttribArray(static_cast<GLuint>(i));
    particles::know_sheets(v);  // before several threads ask

    for (const particles::Instance& in : s.instances()) {
        const vpcf::System& d = v.systems[in.def];
        if (in.p.empty() || in.dormant || !in.visible || d.material == vpcf::kNone || in.view_model != view_model) continue;
        if (d.material >= tex_.size() || !tex_[d.material]) continue;
        const vpcf::Material& m = v.materials[d.material];
        const vpcf::MaterialLook* look = v.looks ? &v.looks[d.material] : nullptr;
        const bool goo = look && look->look == vpcf::LOOK_REFRACT;
        const bool cut = look && look->look == vpcf::LOOK_CUT && m.blend <= vpcf::BLEND_ADDITIVE && cut_.id;
        // v1.0.6 the colour from a second sequence; the alpha of a few goes with the fog.
        const vpcf::MaterialMore* more = v.more ? &v.more[d.material] : nullptr;
        const bool two_rows = more && more->dual == 2 && m.blend <= vpcf::BLEND_ADDSELF;
        if (goo && (!pv.scene || !goo_[0].id || !noise_[d.material])) continue;
        if (goo) flush(v, pv, stats), blobs_.clear();
        // [SDK] a system without a renderer draws nothing; v0.66.2 one with several is drawn by each.
        for (const vpcf::Op* r = particles::draw_op(v, d); r; r = particles::draw_op(v, d, r)) {
        // 0.55.11: [Bin] the renderer's visibility inputs (particles::vis_scales): its pixel
        // input reads the point's pixel visibility (render/pixel_vis) each frame it is drawn.
        Strip t;
        t.vis_on = particles::vis_enabled(v, *r);
        if (t.vis_on) {
            float pixels = 1.f;
            if (particles::vis_uses_pixels(*r) && pixel_vis_)
                pixels = pixel_vis_->fraction(in.uid, particles::vis_point(*r, in), r->p[vpcf::kVisFirst + vpcf::VIS_PROXY_RADIUS]);
            t.vis = particles::vis_scales(*r, in, pv.eye, pixels);
            if (!(t.vis.alpha > 0.f)) continue;  // every particle's alpha would be 0: none drawn ([Ours] exact)
        }
        t.in = &in;
        t.r = r;
        t.material = d.material;
        t.goo = goo;
        t.cut = cut;
        const bool rope = r->type == vpcf::RENDER_ROPE;
        t.tongue = look && look->look == vpcf::LOOK_CABLE && cable_.id;
        t.mod = m.blend == vpcf::BLEND_MOD2X && mod_[0].id;
        t.dual = two_rows && !rope;
        t.frames = cut || t.mod || rope || t.tongue ? 0 : t.dual ? 2 : moves_[d.material] ? 1 : 0;  // which programs
        t.width = static_cast<size_t>(t.dual ? kDualFloats : t.frames || cut ? kTwoFloats : kOneFloats);
        // v1.0.6 pictures large on the screen are drawn as the shape round what shows of them.
        t.trims = v.shapes && more && more->size[0] && focal > 0.f && m.crop[0] == 1.f && m.crop[1] == 1.f && in.p.size() <= kTrimMost;
        const bool cable = rope && look && look->look == vpcf::LOOK_CABLE && look->tall;
        const size_t room = goo ? 0 : in.p.size() * (cable ? static_cast<size_t>(rope_cuts(*r)) * 8 : t.trims ? 8 : 4) * t.width;
        if (goo) {
            build(v, pv, t, 0);
            if (stats) stats->particles += t.particles;
            continue;
        }
        if (floats_ && floats_ + room > kArena) flush(v, pv, stats);
        t.at = floats_;
        t.index_at = indices_;
        floats_ += room;
        if (t.trims) indices_ += in.p.size() * 18;
        waiting_ += in.p.size();
        strips_.push_back(t);
        }  // each renderer
        if (goo) draw_goo(v, d.material, pv, stats);
    }
    flush(v, pv, stats);

    for (int i = 0; i < 5; ++i) glDisableVertexAttribArray(static_cast<GLuint>(i));
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

void ParticleRenderer::flush(const vpcf::View& v, const ParticleView& pv, ParticleDrawStats* stats) {
    if (strips_.empty()) return;
    if (verts_.size() < floats_) verts_.resize(floats_);
    if (idx_.size() < indices_) idx_.resize(indices_);
    constexpr size_t kWorthSharing = 48;  // [Ours] fewer particles are done before a worker has woken
    if (jobs_ && strips_.size() > 1 && waiting_ >= kWorthSharing) {
        struct Work {
            ParticleRenderer* self;
            const vpcf::View* v;
            const ParticleView* pv;
        } work{this, &v, &pv};
        jobs_->parallel_for(static_cast<int>(strips_.size()), [](void* ctx, int item, int worker) {
            const Work& w = *static_cast<const Work*>(ctx);
            w.self->build(*w.v, *w.pv, w.self->strips_[static_cast<size_t>(item)], worker);
        }, &work);
    } else {
        for (Strip& t : strips_) build(v, pv, t, 0);
    }
    for (const Strip& t : strips_) {
        if (stats) stats->particles += t.particles;
        if (t.corners) issue(v, pv, t, stats);
    }
    strips_.clear();
    floats_ = indices_ = waiting_ = 0;
}

void ParticleRenderer::build(const vpcf::View& v, const ParticleView& pv, Strip& t, int worker) {
        const particles::Instance& in = *t.in;
        const vpcf::Op* r = t.r;
        const vpcf::System& d = v.systems[in.def];
        const vpcf::Material& m = v.materials[t.material];
        const vpcf::MaterialLook* look = v.looks ? &v.looks[t.material] : nullptr;
        const vpcf::MaterialMore* more = v.more ? &v.more[t.material] : nullptr;
        const float thins = more && pv.fog[2] > 0.f ? more->fog : 0.f;
        const float focal = focal_;
        const bool goo = t.goo, cut = t.cut, dual = t.dual, trims = t.trims, vis_on = t.vis_on;
        const particles::VisScales& vis = t.vis;
        const size_t width = t.width;
        std::vector<uint32_t>& order = order_[worker];
        // [Bin] render_screen_velocity_rotate: the roll is the direction of the particle's motion
        // in view space (atan2 of its up and right parts) plus the forward angle.
        const vpcf::Op* rot_op = particles::screen_rotate_op(v, d);
        const float rot_cos = rot_op ? cosf(rot_op->p[1] * 0.017453292f) : 1.f;
        const float rot_sin = rot_op ? sinf(rot_op->p[1] * 0.017453292f) : 0.f;
        // v0.66.2 [Bin] the sprite's own axes: the camera's; for one lying flat (2) the control
        // point's, or the world's without one. (3, along its normal: one system in the game, drawn
        // as 0. [Ours])
        const int orient = r->type == vpcf::RENDER_SPRITES ? static_cast<int>(r->p[2]) : 0;
        float flat[2][3] = {{-1, 0, 0}, {0, 1, 0}};
        if (orient == 2) {
            const particles::ControlPoint world;
            const int want = v.v6() ? static_cast<int>(r->p[vpcf::kOrientCp]) : -1;
            const particles::ControlPoint& cp = want < 0 ? world : in.cp[static_cast<size_t>(want < in.cp_count ? want : in.cp_count - 1)];
            for (int k = 0; k < 3; ++k) {
                flat[0][k] = goo ? cp.axis[1][k] : -cp.axis[0][k];
                flat[1][k] = goo ? cp.axis[0][k] : cp.axis[1][k];
            }
        }
        const bool trail = r->type == vpcf::RENDER_TRAIL;
        const bool rope = r->type == vpcf::RENDER_ROPE;  // v0.62.8

        // Back to front when the system sorts.
        order.resize(in.p.size());
        for (size_t i = 0; i < in.p.size(); ++i) order[i] = static_cast<uint32_t>(i);
        if (!rope && (d.flags & vpcf::SYS_SORT) && m.blend == vpcf::BLEND_ALPHA && in.p.size() > 1) {
            std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
                const float da = dot3(in.p[a].pos, pv.fwd), db = dot3(in.p[b].pos, pv.fwd);
                return da > db;
            });
        }

        // Four corners per particle written in place, drawn as indexed quads (a third less
        // vertex data than separate triangles; same image). [Ours]
        // v1.0.6 the colours hold the light: $overbrightfactor, and [SDK] the scene's tonemap scale.
        light_of(m, t.light);
        const float gain = cut || t.mod ? 1.f : t.light[0] * g_scene;
        size_t corners_out = 0, trimmed = 0;
        float* const first = goo ? nullptr : verts_.data() + t.at;
        float* out = first;
        uint16_t* const first_index = trims && !goo ? idx_.data() + t.index_at : nullptr;
        uint16_t* ix = first_index;
        // v0.62.8 render_rope: a strip through the particles in the order they were made, as wide
        // as their radius each side, turned to face the camera. [Ours] straight between them (the
        // game's curve through points on a line is that line), and the texture read across its
        // middle: at the laser sights' texel_size it repeats every eighth of a unit along the
        // beam, which the game's mip levels average.
        // v1.0.1 The Smoker's tongue is a rope whose texture is seen along it: a Catmull-Rom curve through
        // the particles in "subdivision_count" pieces between two, and the way along it so far divided by
        // (the texture's height x "texel_size") for the texture ([Bin] client.dll 0x103c8490, 0x103c1c82).
        // Its shader ([Bin] cable_ps20b): texture x colour (taken as light, not as a shown colour) x the
        // normal map's height squared: over the part of the rope's width the tongue covers that is 1 in
        // the middle and 0.94 at its sides, here a straight line between them.
        if (rope) {
            std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return in.p[a].id < in.p[b].id; });
            const bool cable = look && look->look == vpcf::LOOK_CABLE && look->tall;
            const int cuts = cable ? rope_cuts(*r) : 1;
            const float per = cable ? 1.f / (static_cast<float>(look->tall) * (r->p[1] > 0.f ? r->p[1] : 1.f)) : 0.f;
            float along = cable ? in.time * r->p[2] * per : 0.5f;
            if (cable) along -= floorf(along);
            struct Row {
                float edge[2][3], mid[3], color[4], v;
            } prev{}, now{};
            bool have = false;
            const int n = static_cast<int>(order.size());
            auto at = [&](int i) -> const particles::Particle& { return in.p[order[static_cast<size_t>(i < 0 ? 0 : i >= n ? n - 1 : i)]]; };
            float last[3] = {0, 0, 0};
            for (int i = 0; i < n; ++i) {
                const particles::Particle &p = at(i), &q = at(i + 1);
                for (int c = 0; c < (i + 1 < n ? cuts : 1); ++c) {
                    const float t = static_cast<float>(c) / static_cast<float>(cuts);
                    float pos[3], dir[3];
                    if (!cable) {
                        for (int k = 0; k < 3; ++k) pos[k] = p.pos[k], dir[k] = q.pos[k] - at(i - 1).pos[k];
                    } else {
                        const float *a0 = at(i - 1).pos, *a1 = p.pos, *a2 = q.pos, *a3 = at(i + 2).pos;
                        for (int k = 0; k < 3; ++k) {
                            const float c1 = a2[k] - a0[k], c2 = 2.f * a0[k] - 5.f * a1[k] + 4.f * a2[k] - a3[k], c3 = 3.f * (a1[k] - a2[k]) + a3[k] - a0[k];
                            pos[k] = a1[k] + 0.5f * t * (c1 + t * (c2 + t * c3));
                            dir[k] = c1 + t * (2.f * c2 + t * 3.f * c3);
                        }
                        if (i || c) {
                            const float d[3] = {pos[0] - last[0], pos[1] - last[1], pos[2] - last[2]};
                            along += sqrtf(dot3(d, d)) * per;
                        }
                        memcpy(last, pos, sizeof last);
                    }
                    const float rel[3] = {pos[0] - pv.eye[0], pos[1] - pv.eye[1], pos[2] - pv.eye[2]};
                    const float side[3] = {dir[1] * rel[2] - dir[2] * rel[1], dir[2] * rel[0] - dir[0] * rel[2], dir[0] * rel[1] - dir[1] * rel[0]};
                    const float sl = sqrtf(dot3(side, side));
                    if (sl < 1e-6f || dot3(rel, pv.fwd) <= 0.1f) {
                        have = false;
                        continue;
                    }
                    const float wide = (p.radius + (q.radius - p.radius) * t) / sl;
                    for (int k = 0; k < 3; ++k) {
                        now.edge[0][k] = pos[k] - side[k] * wide;
                        now.edge[1][k] = pos[k] + side[k] * wide;
                        now.mid[k] = pos[k];
                        const float col = p.color[k] + (q.color[k] - p.color[k]) * t;
                        now.color[k] = cable ? powf(fmaxf(col, 0.f), 1.f / 2.2f) : col;
                    }
                    const float ap = p.alpha * p.alpha2, aq = q.alpha * q.alpha2;
                    now.color[3] = fminf(1.f, fmaxf(0.f, ap + (aq - ap) * t));
                    now.v = along;
                    auto put = [&](const float* x, const Row& w, float u, float f) {
                        memcpy(out, x, 12);
                        out[3] = u;
                        out[4] = w.v;
                        for (int k = 0; k < 3; ++k) out[5 + k] = w.color[k] * f * gain;
                        out[8] = w.color[3];
                        out += kOneFloats;
                    };
                    if (have && !cable) {
                        put(prev.edge[0], prev, 0.f, 1.f), put(prev.edge[1], prev, 1.f, 1.f), put(now.edge[1], now, 1.f, 1.f), put(now.edge[0], now, 0.f, 1.f);
                    } else if (have) {
                        constexpr float kSide = 0.87f;  // at the rope's edge, so that the tongue's own side has 0.94
                        put(prev.edge[0], prev, 0.f, kSide), put(prev.mid, prev, 0.5f, 1.f), put(now.mid, now, 0.5f, 1.f), put(now.edge[0], now, 0.f, kSide);
                        put(prev.mid, prev, 0.5f, 1.f), put(prev.edge[1], prev, 1.f, kSide), put(now.edge[1], now, 1.f, kSide), put(now.mid, now, 0.5f, 1.f);
                    }
                    prev = now;
                    have = true;
                }
            }
            t.particles += static_cast<uint32_t>(order.size());
            order.clear();
            corners_out = static_cast<size_t>(out - first) / width;
        }
        for (uint32_t idx : order) {
            const particles::Particle& p = in.p[idx];
            const float rel[3] = {p.pos[0] - pv.eye[0], p.pos[1] - pv.eye[1], p.pos[2] - pv.eye[2]};
            const float depth = dot3(rel, pv.fwd);
            if (depth <= 0.1f) continue;
            float radius = p.radius, alpha = p.alpha * p.alpha2;
            if (vis_on) {
                // [Bin] 0x103cf6d0's list fill: alpha x the alpha scale held to 0..1, radius x the
                // radius scale, before the material's size rules below (in the game's shader).
                alpha *= vis.alpha;
                alpha = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);
                radius *= vis.radius;
            }
            // [SDK] spritecard: sizes are shares of the distance to the eye. The radius is at
            // least $minsize of it; past $startfadesize the sprite fades out, gone at
            // $endfadesize; then it is held to $maxsize. v0.66.2 [Bin] spritecard_vs20: one lying
            // flat keeps its own size; an upright one fades from its radius to half of it before the
            // eye; both fades darken the colour too. The goo's shader has none of this.
            const float l = sqrtf(dot3(rel, rel));
            float dim = 1.f;
            if (goo) {
                if (orient == 2 && l < radius * 0.5f) continue;
            } else {
                const float own = radius;
                radius = fmaxf(radius, m.minsize * l);
                if (radius > m.startfadesize * l) {
                    if (radius > m.endfadesize * l) continue;
                    dim = 1.f - (radius - m.startfadesize * l) / ((m.endfadesize - m.startfadesize) * l);
                }
                radius = orient == 2 ? own : fminf(radius, m.maxsize * l);
                if (orient == 1 && l < radius) {
                    const float t = l / (radius * 0.5f) - 1.f;
                    if (t <= 0.f) continue;
                    dim *= t * t * (3.f - 2.f * t);
                }
            }
            alpha *= dim;
            if (alpha <= 0.f || radius <= 0.f) continue;
            const float shade = dim < 1.f ? powf(dim, 1.f / 2.2f) : 1.f;
            float mid[3], ax[3], ay[3];  // the picture's middle, from it to its right edge, to its lower edge
            if (trail) {
                // [SDK] render_sprite_trail: from the particle back along its velocity, the
                // length its trail time covers (within the min and max), growing in over the fade
                // in time; as wide as the radius, turned to face the camera.
                const float sp = sqrtf(dot3(p.vel, p.vel));
                if (sp < 1e-4f) continue;
                const float dir[3] = {p.vel[0] / sp, p.vel[1] / sp, p.vel[2] / sp};
                float len = sp * p.trail;
                len = fmaxf(r->p[2], fminf(r->p[3], len));
                if (r->p[1] > 0.f) len *= fminf(1.f, p.age / r->p[1]);
                float side[3] = {dir[1] * rel[2] - dir[2] * rel[1], dir[2] * rel[0] - dir[0] * rel[2], dir[0] * rel[1] - dir[1] * rel[0]};
                const float sl = sqrtf(dot3(side, side));
                if (sl < 1e-6f) continue;
                for (int k = 0; k < 3; ++k) side[k] *= radius / sl;
                for (int k = 0; k < 3; ++k) {
                    ax[k] = side[k];
                    ay[k] = -0.5f * len * dir[k];
                    mid[k] = p.pos[k] + ay[k];
                }
            } else {
                // Camera-facing (or standing, or lying), turned by the particle's roll.
                const float *right = pv.right, *up = pv.up;
                float own_right[3];
                static const float kUp[3] = {0, 0, 1};
                if (orient == 1) {
                    const float n = sqrtf(rel[0] * rel[0] + rel[1] * rel[1]);
                    if (n < 1e-6f) continue;
                    own_right[0] = rel[1] / n;
                    own_right[1] = -rel[0] / n;
                    own_right[2] = 0.f;
                    right = own_right;
                    up = kUp;
                } else if (orient == 2) {
                    right = flat[0];
                    up = flat[1];
                }
                float cs, sn;
                if (rot_op) {
                    // atan2(vy, vx) + the forward angle, as its cosine and sine directly:
                    // the same values without the trigonometry ([Ours] exact rewrite).
                    const float vx = dot3(p.vel, pv.right), vy = dot3(p.vel, pv.up);
                    const float len = sqrtf(vx * vx + vy * vy);
                    const float cx = len > 0.f ? vx / len : 1.f, sy = len > 0.f ? vy / len : 0.f;
                    cs = (cx * rot_cos - sy * rot_sin) * radius;
                    sn = (sy * rot_cos + cx * rot_sin) * radius;
                } else if (p.rot != 0.f) {
                    cs = cosf(p.rot) * radius;
                    sn = (goo && orient == 2 ? -sinf(p.rot) : sinf(p.rot)) * radius;
                } else {
                    cs = radius;
                    sn = 0.f;
                }
                // [SDK] $cropfactor scales the sprite's x and y before it is turned. v0.66.2 seen from
                // behind (Rotation Yaw Flip Random) left and right change places, v1.1.0 and turned away it is narrower. [Bin] spritecard_vs20;
                // not for one lying flat, nor the goo.
                const float crx = m.crop[0], cry = m.crop[1], side = !goo && orient != 2 ? p.side : 1.f;
                for (int k = 0; k < 3; ++k) {
                    mid[k] = p.pos[k];
                    ax[k] = (cs * side * right[k] + sn * up[k]) * crx;
                    ay[k] = (sn * side * right[k] - cs * up[k]) * cry;
                }
            }
            alpha = fminf(1.f, alpha);
            if (goo) {
                Blob b;
                memcpy(b.mid, mid, sizeof mid);
                memcpy(b.x, ax, sizeof ax);
                memcpy(b.y, ay, sizeof ay);
                memcpy(b.color, p.color, sizeof b.color);
                b.alpha = alpha;
                blobs_.push_back(b);
                ++t.particles;
                continue;
            }
            float uv[4], uv2[4];
            int which[2];
            const float blend = particles::frame_uv(v, m, r, p, uv, uv2, which);
            // [SDK] $cropfactor: the frame's centred share, the same share as the sprite.
            const float cu = trail ? 0.5f : 0.5f * m.crop[0], cv = trail ? 0.5f : 0.5f * m.crop[1];
            static const float kSquare[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            const float (*at)[2] = kSquare;
            float shape[sprite::kSides][2], a[sprite::kSides];
            int n = 4;
            for (float& x : a) x = alpha;
            // [Bin] spritecard_vs20, stdshader_dx9.dll 0x10034160: $vertexfogamount x the fog (not
            // squared) at each corner is taken from its alpha.
            if (thins > 0.f)
                for (int i = 0; i < 4; ++i) {
                    const float x = mid[0] + ax[0] * kSquare[i][0] + ay[0] * kSquare[i][1] - pv.eye[0], y = mid[1] + ax[1] * kSquare[i][0] + ay[1] * kSquare[i][1] - pv.eye[1];
                    a[i] *= 1.f - thins * rmath::fog_share(pv.fog, sqrtf(x * x + y * y));
                }
            // v1.0.6 only the shape round what shows, the wider of both frames'.
            if (trims && radius * focal * 2.f > kTrimPixels * depth && (thins <= 0.f || (a[0] == a[1] && a[1] == a[2] && a[2] == a[3]))) {
                float area, unit;
                if (orient == 0 && !trail) unit = depth / focal, area = 4.f * radius * radius / (unit * unit);
                else seen(ax, ay, rel, focal, &area, &unit);
                const float tw = (uv[2] - uv[0]) * static_cast<float>(more->size[0]), th = (uv[3] - uv[1]) * static_cast<float>(more->size[1]);
                const float half = trail || orient ? fminf(sqrtf(dot3(ax, ax)), sqrtf(dot3(ay, ay))) : radius;
                const int level = area > kTrimPixels * kTrimPixels ? level_of(0.5f * fmaxf(tw, th) * unit / half) : 2;
                if (level < 2) {
                    const uint32_t whole = v.header->frames.count + d.material;
                    const sprite::Shape& s1 = v.shapes[which[0] < 0 ? whole : static_cast<uint32_t>(which[0])];
                    const sprite::Shape& s2 = v.shapes[which[1] < 0 ? whole : static_cast<uint32_t>(which[1])];
                    const int16_t *e1 = level ? s1.far : s1.close, *e2 = level ? s2.far : s2.close;
                    int16_t sides[sprite::kSides];
                    for (int k = 0; k < sprite::kSides; ++k) sides[k] = blend > 0.f && e2[k] > e1[k] ? e2[k] : e1[k];
                    if (sprite::share(sides) < 0.95f) {
                        sprite::corners(sides, shape);
                        at = shape;
                        n = sprite::kSides;
                        for (int k = 4; k < sprite::kSides; ++k) a[k] = a[0];
                    }
                }
            }
            if (n == 8 && !trimmed++) {  // the first of these: from here on the triangles are listed one by one
                for (size_t q = 0; q < corners_out; q += 4)
                    for (int k : {0, 1, 2, 0, 2, 3}) *ix++ = static_cast<uint16_t>(q + static_cast<size_t>(k));
            }
            if (trimmed) {
                static const uint8_t kFour[6] = {0, 1, 2, 0, 2, 3}, kEight[18] = {0, 1, 2, 0, 2, 3, 7, 0, 3, 7, 3, 4, 6, 7, 4, 6, 4, 5};
                const uint8_t* list = n == 8 ? kEight : kFour;
                for (int k = 0; k < (n == 8 ? 18 : 6); ++k) *ix++ = static_cast<uint16_t>(corners_out + list[k]);
            }
            corners_out += static_cast<size_t>(n);
            const float col[3] = {p.color[0] * shade * gain, p.color[1] * shade * gain, p.color[2] * shade * gain};
            auto place = [&](int i) {
                for (int k = 0; k < 3; ++k) out[k] = mid[k] + ax[k] * at[i][0] + ay[k] * at[i][1];
            };
            if (dual) {
                float second[4], second2[4];
                const float blend2 = particles::frame_uv_second(v, m, more->zoom, r, p, second, second2);
                for (int i = 0; i < n; ++i) {
                    place(i);
                    const float s = 0.5f + cu * at[i][0], t = 0.5f + cv * at[i][1];
                    const float* q[4] = {uv, uv2, second, second2};
                    for (int k = 0; k < 4; ++k) {
                        out[3 + k * 2] = q[k][0] + (q[k][2] - q[k][0]) * s;
                        out[4 + k * 2] = q[k][1] + (q[k][3] - q[k][1]) * t;
                    }
                    for (int k = 0; k < 3; ++k) out[11 + k] = col[k];
                    out[14] = a[i];
                    out[15] = blend;
                    out[16] = blend2;
                    out += kDualFloats;
                }
            } else if (width == kOneFloats) {
                for (int i = 0; i < n; ++i) {
                    place(i);
                    out[3] = uv[0] + (uv[2] - uv[0]) * (0.5f + cu * at[i][0]);
                    out[4] = uv[1] + (uv[3] - uv[1]) * (0.5f + cv * at[i][1]);
                    for (int k = 0; k < 3; ++k) out[5 + k] = col[k];
                    out[8] = a[i];
                    out += kOneFloats;
                }
            } else {
                // v0.66.2 a cut sprite's outline goes where the next frame would.
                float edge_rgb[3] = {0, 0, 0};
                if (cut)
                    for (int k = 0; k < 3; ++k) edge_rgb[k] = look->outline_color[k] * (look->outline_own ? p.glow[k] : 1.f) * shade;
                for (int i = 0; i < n; ++i) {
                    place(i);
                    const float s = 0.5f + cu * at[i][0], t = 0.5f + cv * at[i][1];
                    out[3] = uv[0] + (uv[2] - uv[0]) * s;
                    out[4] = uv[1] + (uv[3] - uv[1]) * t;
                    out[5] = cut ? edge_rgb[0] : uv2[0] + (uv2[2] - uv2[0]) * s;
                    out[6] = cut ? edge_rgb[1] : uv2[1] + (uv2[3] - uv2[1]) * t;
                    for (int k = 0; k < 3; ++k) out[7 + k] = col[k];
                    out[10] = a[i];
                    out[11] = cut ? edge_rgb[2] : blend;
                    out += kTwoFloats;
                }
            }
            ++t.particles;
        }
        t.corners = corners_out;
        t.indices = trimmed ? static_cast<size_t>(ix - first_index) : 0;
}

void ParticleRenderer::issue(const vpcf::View& v, const ParticleView& pv, const Strip& t, ParticleDrawStats* stats) {
    const vpcf::Material& m = v.materials[t.material];
    const vpcf::MaterialLook* look = v.looks ? &v.looks[t.material] : nullptr;
    const vpcf::MaterialMore* more = v.more ? &v.more[t.material] : nullptr;
    const bool cut = t.cut, dual = t.dual, mod = t.mod, tongue = t.tongue;
    const int frames = t.frames;
    const size_t width = t.width;
    const size_t quads = t.indices ? 0 : t.corners / 4;
    if (quad_idx_.size() < quads * 6 && quad_idx_.size() < kMaxQuads * 6) {
        const size_t want = quads < kMaxQuads ? quads : kMaxQuads;
        quad_idx_.resize(want * 6);
        for (size_t q = 0; q < want; ++q) {
            const uint16_t b = static_cast<uint16_t>(q * 4);
            uint16_t* ix = &quad_idx_[q * 6];
            ix[0] = b; ix[1] = static_cast<uint16_t>(b + 1); ix[2] = static_cast<uint16_t>(b + 2);
            ix[3] = b; ix[4] = static_cast<uint16_t>(b + 2); ix[5] = static_cast<uint16_t>(b + 3);
        }
    }
    switch (m.blend) {
        case vpcf::BLEND_ADDITIVE: glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
        case vpcf::BLEND_ADDSELF: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        case vpcf::BLEND_MOD2X:
            if (mod) {
                glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
                break;
            }
            // fall through
        default: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
    }
    // (An $additive sprite whose alpha needs no lift is only added: the program of the plain ones.)
    const uint32_t kind = m.blend > vpcf::BLEND_ADDSELF || (m.blend == vpcf::BLEND_ADDITIVE && t.light[2] == 0.f) ? 0u : m.blend;
    Prog& pg = cut ? cut_ : mod ? mod_[more && more->grey && mod_[1].id ? 1 : 0] : tongue ? cable_ : progs_[frames][kind];
    use(pg, pv);
    if (cut) {
        const float* e = look->outline_at;
        auto over = [](float x) { return x > 1e-6f ? 1.f / x : 1e6f; };
        glUniform4f(pg.params, powf(m.overbright, 1.f / 2.2f) * g_scene, look->outline_color[3], look->outline ? 1.f : 0.f, 0.f);
        glUniform4f(pg.edge, e[0], over(e[1] - e[0]), over(e[3] - e[2]), e[3]);
    } else if (mod) {
        glUniform4f(pg.params, 2.f * m.overbright, 0.f, 0.f, 0.f);
    } else if (kind && !tongue) {
        glUniform4f(pg.params, 0.f, t.light[1], t.light[2], 0.f);
    }
    glBindTexture(GL_TEXTURE_2D, tex_[t.material]);
    // v1.0.6 [SDK] $ignorez: whatever stands before it (its renderer's visibility inputs fade it).
    const bool noz = more && more->noz;
    if (noz) glDisable(GL_DEPTH_TEST);
    const GLsizei stride = static_cast<GLsizei>(width * sizeof(float));
    const int uvs = width == kOneFloats ? 2 : 4, second = dual ? 4 : 0;
    // 16-bit indices reach kMaxQuads quads; more go in further draws, in order.
    for (size_t first = 0; first < t.corners; first += kMaxQuads * 4) {
        const size_t n = t.corners - first < kMaxQuads * 4 ? t.corners - first : kMaxQuads * 4;
        const float* base = verts_.data() + t.at + first * width;
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, base);
        glVertexAttribPointer(1, uvs, GL_FLOAT, GL_FALSE, stride, base + 3);
        if (dual) glVertexAttribPointer(2, second, GL_FLOAT, GL_FALSE, stride, base + 3 + uvs);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, base + 3 + uvs + second);
        if (uvs == 4) glVertexAttribPointer(4, dual ? 2 : 1, GL_FLOAT, GL_FALSE, stride, base + 7 + uvs + second);
        if (t.indices) glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(t.indices), GL_UNSIGNED_SHORT, idx_.data() + t.index_at);
        else glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(n / 4 * 6), GL_UNSIGNED_SHORT, quad_idx_.data());
        if (stats) ++stats->draws;
    }
    if (noz) glEnable(GL_DEPTH_TEST);
}

void ParticleRenderer::use(Prog& p, const ParticleView& pv) {
    glUseProgram(p.id);
    if (p.view == view_) return;
    p.view = view_;
    glUniformMatrix4fv(p.vp, 1, GL_FALSE, pv.view_proj.m);
    if (p.fog != -1) {
        float fog_u[12];
        rmath::fog_uniforms(pv.view_proj, pv.fog, fog_u);  // v0.65.0 the game's fog (fog_math.h)
        glUniform4fv(p.fog, 3, fog_u);
    }
    if (p.fog_color != -1) glUniform3f(p.fog_color, pv.fog_color[0], pv.fog_color[1], pv.fog_color[2]);
    if (p.tex != -1) glUniform1i(p.tex, 0);
    if (p.scene != -1) glUniform1i(p.scene, 1);
    if (p.noise != -1) glUniform1i(p.noise, 2);
    if (p.top != -1) glUniform1f(p.top, pv.scene_top);
}

// v1.0.6 The goo of one pool: blobs_ over each other, each a bent, green picture of what was there before all of
// them, up to eleven for every pixel of the screen when one stands in it. Most cover wholly in the middle, so
// what lies under the topmost of those is never seen: it need not be drawn. What the others over it leave through,
// it gets: the same picture. Three steps, by one bit of the stencil:
//   1. every covering middle (sprite::Solid) sets the bit and blackens: from here "how much still gets through" is
//      the picture's alpha, all of it;
//   2. where no bit is: the sprites as ever, the last on top;
//   3. where it is: from the topmost down, each by what still gets through; after some of them, those that
//      covered take the bit away, and the rest beneath is left out.
// tests/host/sprite_shape_test.cpp has the proof. From old files, without shapes: as step 2 everywhere. [Ours]
void ParticleRenderer::draw_goo(const vpcf::View& v, uint32_t material, const ParticleView& pv, ParticleDrawStats* stats) {
    if (blobs_.empty()) return;
    const sprite::Solid* solid = v.solids && v.solids[material].ok() ? &v.solids[material] : nullptr;
    const float focal = focal_;
    const float texels = v.more ? 0.5f * static_cast<float>(v.more[material].size[0] > v.more[material].size[1] ? v.more[material].size[0] : v.more[material].size[1]) : 0.f;
    bool blue = false;
    float all = 0;
    size_t covering = 0;
    for (Blob& b : blobs_) {
        const float rel[3] = {b.mid[0] - pv.eye[0], b.mid[1] - pv.eye[1], b.mid[2] - pv.eye[2]};
        float unit = 0;
        b.area = 0;
        if (focal > 0.f) seen(b.x, b.y, rel, focal, &b.area, &unit);
        b.area = fminf(b.area, kScreenPixels);
        b.level = solid && texels > 0.f && b.area > kGooSmallest ? level_of(texels * unit / sqrtf(fminf(dot3(b.x, b.x), dot3(b.y, b.y)))) : 2;
        blue = blue || b.color[2] > 0.f;
        if (b.level < 2 && b.alpha >= 1.f) ++covering, all += b.area;
    }
    if (blobs_.size() * static_cast<size_t>(kBlobCorners) > 65535) return;  // (the game's pools have 360)
    // The corners: the square's four, or round what shows, round what covers, and the middle.
    static std::vector<GooVertex> corners;
    corners.clear();
    std::vector<uint16_t>& ix = idx_;
    ix.clear();
    auto corner = [&](const Blob& b, const uint16_t color[4], float x, float y) {
        GooVertex o;
        for (int k = 0; k < 3; ++k) o.pos[k] = b.mid[k] + b.x[k] * x + b.y[k] * y;
        o.at[0] = static_cast<int16_t>(lrintf(x * (0.5f * 32767.f)));
        o.at[1] = static_cast<int16_t>(lrintf(y * (0.5f * 32767.f)));
        memcpy(o.color, color, sizeof o.color);
        corners.push_back(o);
    };
    for (Blob& b : blobs_) {
        b.first = static_cast<uint16_t>(corners.size());
        uint16_t color[4];
        for (int k = 0; k < 4; ++k) color[k] = static_cast<uint16_t>(fminf(1.f, fmaxf(0.f, k < 3 ? b.color[k] : b.alpha)) * 65535.f + 0.5f);
        if (b.level > 1) {
            corner(b, color, -1, -1), corner(b, color, 1, -1), corner(b, color, 1, 1), corner(b, color, -1, 1);
            continue;
        }
        for (const auto& p : solid->outer[b.level]) corner(b, color, p[0], p[1]);
        for (const auto& p : solid->inner[b.level]) corner(b, color, p[0], p[1]);
        corner(b, color, solid->mid[0], solid->mid[1]);
    }
    // The triangles. The middle of a covering one is the same ones in all steps: the same pixels, the same depths.
    constexpr int kR = sprite::kRays;
    auto tri = [&](const Blob& b, int p, int q, int r) {
        for (int k : {p, q, r}) ix.push_back(static_cast<uint16_t>(b.first + k));
    };
    auto fan = [&](const Blob& b, int ring) {
        for (int k = 0; k < kR; ++k) tri(b, kR * 2, ring + k, ring + (k + 1) % kR);
    };
    auto rim = [&](const Blob& b) {
        for (int k = 0; k < kR; ++k) {
            const int n = (k + 1) % kR;
            tri(b, k, n, kR + n);
            tri(b, k, kR + n, kR + k);
        }
    };
    auto covers = [](const Blob& b) { return b.level < 2 && b.alpha >= 1.f; };
    struct Run {
        size_t from[2], count[2];  // of the triangles that draw, and of the middles that then take the bit away
    };
    static std::vector<Run> runs;
    runs.clear();
    const size_t outer = ix.size();
    for (const Blob& b : blobs_) {
        if (b.level > 1) tri(b, 0, 1, 2), tri(b, 0, 2, 3);
        else if (covers(b)) rim(b);
        else fan(b, 0);
    }
    const size_t outer_count = ix.size() - outer, marks = ix.size();
    for (size_t i = blobs_.size(); covering && i-- > 0;)
        if (covers(blobs_[i])) fan(blobs_[i], kR);
    const size_t marks_count = ix.size() - marks;
    if (covering) {
        // As few steps down as leave little drawn in vain: a quarter of the screen of middles at a time.
        const float most = fmaxf(kScreenPixels * 0.25f, all / 40.f);
        float area = 0;
        size_t from = ix.size(), mark = marks, done = marks;
        for (size_t i = blobs_.size(); i-- > 0;) {
            const Blob& b = blobs_[i];
            if (b.level > 1) tri(b, 0, 1, 2), tri(b, 0, 2, 3);
            else if (!covers(b)) fan(b, 0);
            else rim(b), fan(b, kR), area += b.area, done += static_cast<size_t>(kFan);
            if (area < most && i > 0) continue;
            runs.push_back({{from, mark}, {ix.size() - from, done - mark}});
            from = ix.size();
            mark = done;
            area = 0;
        }
    }
    // v1.1.0 a user's log had one draw of 424 ms among 82 frames with acid, without a word about where.
    const uint64_t t0 = plat::now_us();
    if (!goo_vbo_) glGenBuffers(1, &goo_vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, goo_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizei>(corners.size() * sizeof(GooVertex)), corners.data(), GL_DYNAMIC_DRAW);
    const uint64_t t1 = plat::now_us();
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GooVertex), reinterpret_cast<void*>(offsetof(GooVertex, pos)));
    glVertexAttribPointer(1, 2, GL_SHORT, GL_TRUE, sizeof(GooVertex), reinterpret_cast<void*>(offsetof(GooVertex, at)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_SHORT, GL_TRUE, sizeof(GooVertex), reinterpret_cast<void*>(offsetof(GooVertex, color)));
    const unsigned pictures[3] = {tex_[material], pv.scene, noise_[material]};
    for (int t = 2; t >= 0; --t) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + t));
        glBindTexture(GL_TEXTURE_2D, pictures[t]);
    }
    auto draw = [&](size_t from, size_t count) {
        if (!count) return;
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(count), GL_UNSIGNED_SHORT, ix.data() + from);
        if (stats) ++stats->draws;
    };
    Prog& goo = goo_[blue && goo_[1].id ? 1 : 0];
    if (covering && goo_plain_.id) {
        use(goo_plain_, pv);
        glUniform4f(goo_plain_.params, 0.f, 0.f, 0.f, 1.f);
        glDisable(GL_BLEND);
        glEnable(GL_STENCIL_TEST);
        glStencilMask(kGooBit);
        glStencilFunc(GL_ALWAYS, kGooBit, kGooBit);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        draw(marks, marks_count);
        glUniform4f(goo_plain_.params, 0.f, 0.f, 0.f, 0.f);
        glEnable(GL_BLEND);
        glStencilFunc(GL_NOTEQUAL, kGooBit, kGooBit);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    } else {
        runs.clear();
    }
    use(goo, pv);
    const float push = v.looks[material].refract;
    glUniform4f(goo.params, 2.f * push, -2.f * push * pv.scene_top, -push, push * pv.scene_top);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    draw(outer, outer_count);
    if (!runs.empty()) {
        glStencilFunc(GL_EQUAL, kGooBit, kGooBit);
        glBlendFuncSeparate(GL_DST_ALPHA, GL_ONE, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
        for (const Run& r : runs) {
            draw(r.from[0], r.count[0]);
            if (!r.count[1]) continue;
            use(goo_plain_, pv);  // (nothing, by all that gets through)
            glStencilOp(GL_KEEP, GL_KEEP, GL_ZERO);
            draw(r.from[1], r.count[1]);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
            use(goo, pv);
        }
    }
    if (covering && goo_plain_.id) {
        glDisable(GL_STENCIL_TEST);
        glStencilMask(0xFF);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    for (int t = 2; t >= 0; --t) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + t));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    const uint64_t t2 = plat::now_us();
    if (t2 - t0 > 30000)
        LOGI("particles: an acid pool of %u sprites, %u corners: %.1f ms to store them, %.1f ms to draw them", static_cast<unsigned>(blobs_.size()),
             static_cast<unsigned>(corners.size()), static_cast<double>(t1 - t0) / 1000.0, static_cast<double>(t2 - t1) / 1000.0);
}

}  // namespace render
